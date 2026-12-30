#include "subtitle_parser.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace zonafilme {

namespace {

void appendUtf8Codepoint(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// Convert Windows-1250 / ISO-8859-2 bytes to Unicode codepoints with Romanian comma-below normalization.
uint32_t cp1250ToUnicode(unsigned char b) {
    if (b < 0x80) return b;
    switch (b) {
        // Romanian specific mappings (Windows-1250 & ISO-8859-2 overlap)
        case 0x8A: return 0x0218; // Ș (mapped from Š/Ş in older RO subs -> Ș or Š; wait: 0xAA is Ş in CP1250/ISO-8859-2)
        case 0x8E: return 0x017D; // Ž
        case 0x9A: return 0x0219; // ș fallback
        case 0x9E: return 0x017E; // ž
        case 0x80: return 0x20AC; // €
        case 0x82: return 0x201A;
        case 0x84: return 0x201E;
        case 0x85: return 0x2026; // …
        case 0x91: return 0x2018;
        case 0x92: return 0x2019;
        case 0x93: return 0x201C;
        case 0x94: return 0x201D;
        case 0x96: return 0x2013; // –
        case 0x97: return 0x2014; // —
        case 0xA0: return 0x0020; // NBSP -> space
        case 0xAA: return 0x0218; // Ş -> Ș (Romanian S-comma)
        case 0xBA: return 0x0219; // ş -> ș (Romanian s-comma)
        case 0xDE: return 0x021A; // Ţ -> Ț (Romanian T-comma)
        case 0xFE: return 0x021B; // ţ -> ț (Romanian t-comma)
        case 0xC2: return 0x00C2; // Â
        case 0xE2: return 0x00E2; // â
        case 0xC3: return 0x0102; // Ă
        case 0xE3: return 0x0103; // ă
        case 0xCE: return 0x00CE; // Î
        case 0xEE: return 0x00EE; // î
        case 0xAB: return 0x00AB; // «
        case 0xBB: return 0x00BB; // »
        default:   return b;
    }
}

// Normalize legacy UTF-8 cedilla letters (Ş/ş U+015E/U+015F, Ţ/ţ U+0162/U+0163) to Romanian comma-below (Ș/ș/Ț/ț)
std::string normalizeRomanianUtf8(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c0 = static_cast<unsigned char>(s[i]);
        if (i + 1 < s.size() && c0 == 0xC5) {
            unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
            if (c1 == 0x9E) { // U+015E Ş -> U+0218 Ș (C8 98)
                out.push_back(static_cast<char>(0xC8));
                out.push_back(static_cast<char>(0x98));
                ++i;
                continue;
            }
            if (c1 == 0x9F) { // U+015F ş -> U+0219 ș (C8 99)
                out.push_back(static_cast<char>(0xC8));
                out.push_back(static_cast<char>(0x99));
                ++i;
                continue;
            }
            if (c1 == 0xA2) { // U+0162 Ţ -> U+021A Ț (C8 9A)
                out.push_back(static_cast<char>(0xC8));
                out.push_back(static_cast<char>(0x9A));
                ++i;
                continue;
            }
            if (c1 == 0xA3) { // U+0163 ţ -> U+021B ț (C8 9B)
                out.push_back(static_cast<char>(0xC8));
                out.push_back(static_cast<char>(0x9B));
                ++i;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

void replaceAll(std::string& str, const std::string& from, const std::string& to) {
    size_t pos = 0;
    while ((pos = str.find(from, pos)) != std::string::npos) {
        str.replace(pos, from.size(), to);
        pos += to.size();
    }
}

bool parseTimestamp(const std::string& token, double& outSec) {
    std::string s = trim(token);
    // Strip WebVTT cue settings after space
    size_t sp = s.find(' ');
    if (sp != std::string::npos) s = s.substr(0, sp);

    // Replace comma with dot for milliseconds
    for (char& c : s) {
        if (c == ',') c = '.';
    }

    std::vector<std::string> parts;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ':')) {
        parts.push_back(item);
    }
    if (parts.size() < 2 || parts.size() > 3) return false;

    double hours = 0.0;
    double minutes = 0.0;
    double seconds = 0.0;
    if (parts.size() == 3) {
        hours = std::strtod(parts[0].c_str(), nullptr);
        minutes = std::strtod(parts[1].c_str(), nullptr);
        seconds = std::strtod(parts[2].c_str(), nullptr);
    } else {
        minutes = std::strtod(parts[0].c_str(), nullptr);
        seconds = std::strtod(parts[1].c_str(), nullptr);
    }

    outSec = hours * 3600.0 + minutes * 60.0 + seconds;
    return true;
}

} // namespace

void SubtitleTrack::clear() {
    cues_.clear();
}

bool SubtitleTrack::isValidUtf8(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c <= 0x7F) {
            ++i;
        } else if ((c & 0xE0) == 0xC0) {
            if (i + 1 >= s.size()) return false;
            unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
            if ((c1 & 0xC0) != 0x80 || c < 0xC2) return false;
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            if (i + 2 >= s.size()) return false;
            unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
            unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80) return false;
            i += 3;
        } else if ((c & 0xF8) == 0xF0) {
            if (i + 3 >= s.size()) return false;
            unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
            unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
            unsigned char c3 = static_cast<unsigned char>(s[i + 3]);
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 || (c3 & 0xC0) != 0x80) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

std::string SubtitleTrack::ensureUtf8Romanian(const std::string& raw) {
    size_t start = 0;
    if (raw.size() >= 3 &&
        static_cast<unsigned char>(raw[0]) == 0xEF &&
        static_cast<unsigned char>(raw[1]) == 0xBB &&
        static_cast<unsigned char>(raw[2]) == 0xBF) {
        start = 3;
    }
    std::string body = start > 0 ? raw.substr(start) : raw;
    if (isValidUtf8(body)) {
        return normalizeRomanianUtf8(body);
    }

    std::string converted;
    converted.reserve(body.size() * 2);
    for (unsigned char b : body) {
        appendUtf8Codepoint(converted, cp1250ToUnicode(b));
    }
    return converted;
}

std::string SubtitleTrack::cleanMarkup(const std::string& text) {
    std::string out;
    out.reserve(text.size());

    bool inAngle = false;
    bool inCurly = false;
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (c == '<') {
            inAngle = true;
            continue;
        }
        if (c == '>' && inAngle) {
            inAngle = false;
            continue;
        }
        if (c == '{' && i + 1 < text.size() && text[i + 1] == '\\') {
            inCurly = true;
            continue;
        }
        if (c == '}' && inCurly) {
            inCurly = false;
            continue;
        }
        if (!inAngle && !inCurly) {
            out.push_back(c);
        }
    }

    replaceAll(out, "&amp;", "&");
    replaceAll(out, "&lt;", "<");
    replaceAll(out, "&gt;", ">");
    replaceAll(out, "&quot;", "\"");
    replaceAll(out, "&#39;", "'");
    replaceAll(out, "&apos;", "'");
    replaceAll(out, "&nbsp;", " ");

    return trim(out);
}

bool SubtitleTrack::parse(const std::string& rawData) {
    cues_.clear();
    if (rawData.empty()) return false;

    std::string utf8 = ensureUtf8Romanian(rawData);

    // Split into lines normalizing CRLF / CR -> LF
    std::vector<std::string> lines;
    std::string cur;
    for (size_t i = 0; i < utf8.size(); ++i) {
        char c = utf8[i];
        if (c == '\r') {
            if (i + 1 < utf8.size() && utf8[i + 1] == '\n') ++i;
            lines.push_back(cur);
            cur.clear();
        } else if (c == '\n') {
            lines.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) lines.push_back(cur);

    size_t i = 0;
    while (i < lines.size()) {
        std::string line = trim(lines[i]);
        if (line.empty() || line == "WEBVTT" || line.rfind("WEBVTT ", 0) == 0 ||
            line.rfind("NOTE", 0) == 0 || line.rfind("STYLE", 0) == 0 || line.rfind("REGION", 0) == 0) {
            ++i;
            continue;
        }

        size_t arrow = line.find("-->");
        if (arrow == std::string::npos) {
            // Possibly a numeric SRT index or WebVTT cue ID; inspect next line
            if (i + 1 < lines.size() && lines[i + 1].find("-->") != std::string::npos) {
                ++i;
                line = trim(lines[i]);
                arrow = line.find("-->");
            } else {
                ++i;
                continue;
            }
        }

        std::string left = line.substr(0, arrow);
        std::string right = line.substr(arrow + 3);
        double startSec = 0.0;
        double endSec = 0.0;
        if (!parseTimestamp(left, startSec) || !parseTimestamp(right, endSec)) {
            ++i;
            continue;
        }

        ++i;
        SubtitleCue cue;
        cue.startSec = startSec;
        cue.endSec = endSec;
        while (i < lines.size()) {
            std::string rawText = trim(lines[i]);
            if (rawText.empty()) {
                ++i;
                break;
            }
            std::string cleaned = cleanMarkup(rawText);
            if (!cleaned.empty()) {
                cue.lines.push_back(std::move(cleaned));
            }
            ++i;
        }
        if (!cue.lines.empty() && cue.endSec >= cue.startSec) {
            cues_.push_back(std::move(cue));
        }
    }

    std::sort(cues_.begin(), cues_.end(), [](const SubtitleCue& a, const SubtitleCue& b) {
        return a.startSec < b.startSec;
    });
    return !cues_.empty();
}

const SubtitleCue* SubtitleTrack::findCue(double timeSec, double offsetSec) const {
    if (cues_.empty()) return nullptr;
    double t = timeSec + offsetSec;
    if (t < 0.0) return nullptr;

    // Binary search for first cue with startSec > t
    auto it = std::upper_bound(cues_.begin(), cues_.end(), t, [](double val, const SubtitleCue& cue) {
        return val < cue.startSec;
    });

    if (it == cues_.begin()) return nullptr;
    --it;
    if (t >= it->startSec && t <= it->endSec) {
        return &(*it);
    }
    // Handle overlapping cues just before `it`
    while (it != cues_.begin()) {
        --it;
        if (t >= it->startSec && t <= it->endSec) {
            return &(*it);
        }
        if (t - it->startSec > 20.0) break;
    }
    return nullptr;
}

std::vector<std::string> SubtitleTrack::findActiveLines(double timeSec, double offsetSec) const {
    std::vector<std::string> result;
    if (cues_.empty()) return result;
    double t = timeSec + offsetSec;
    if (t < 0.0) return result;

    auto it = std::upper_bound(cues_.begin(), cues_.end(), t, [](double val, const SubtitleCue& cue) {
        return val < cue.startSec;
    });

    std::vector<const SubtitleCue*> active;
    while (it != cues_.begin()) {
        --it;
        if (t <= it->endSec) {
            active.push_back(&(*it));
        } else if (t - it->startSec > 30.0) {
            break;
        }
    }
    if (active.empty()) return result;

    std::reverse(active.begin(), active.end());
    for (const SubtitleCue* cue : active) {
        for (const std::string& line : cue->lines) {
            result.push_back(line);
            if (result.size() >= 4) return result;
        }
    }
    return result;
}

} // namespace zonafilme
