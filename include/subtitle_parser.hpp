#pragma once

#include <string>
#include <vector>

namespace zonafilme {

struct SubtitleCue {
    double startSec = 0.0;
    double endSec = 0.0;
    std::vector<std::string> lines;
};

class SubtitleTrack {
public:
    void clear();
    bool parse(const std::string& rawData);

    bool empty() const { return cues_.empty(); }
    size_t count() const { return cues_.size(); }

    // Finds active cue at playback time (applying sync offset in seconds).
    const SubtitleCue* findCue(double timeSec, double offsetSec = 0.0) const;

    // Collects all simultaneously active subtitle lines (overlapping cues, chronological order, max 4 lines).
    std::vector<std::string> findActiveLines(double timeSec, double offsetSec = 0.0) const;

    // Utilities exposed for testing/diagnostics
    static bool isValidUtf8(const std::string& s);
    static std::string ensureUtf8Romanian(const std::string& raw);
    static std::string cleanMarkup(const std::string& text);

private:
    std::vector<SubtitleCue> cues_;
};

} // namespace zonafilme
