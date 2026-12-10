#pragma once
#include <cmath>
#include <algorithm>
namespace meterbar {
// ---------- Auto Trim (v0.30.0) ----------
// Jackson (2026-12-10): "it tries to get the correct amount of trim
// for it without changing — ah perfect." A slow LEVEL-MATCHER, not a
// compressor and not a gain rider: it observes the K-weighted
// short-term LUFS (the LoudnessEngine's 3 s window — already a
// multi-second average) and steers PresetState::trimDb until that
// level sits in the target zone, then it SETTLES AND HOLDS. Inside
// the deadband the returned trim is bit-identical — no continuous
// micro-corrections, ever. It re-adjusts only when the level has
// drifted PERSISTENTLY out of the zone (the confirm window below),
// which is what a source switch or a lasting level change looks
// like; song dynamics that merely pass through never move it.
//
// The observation is POST-trim (AudioEngine applies the trim gain
// before the loudness fan-out), so the observed level moves exactly
// 1 dB per 1 dB of trim: the trim that centres the current
// programme is (current trim + error). Steering walks toward that
// value at the slew rate; as the trim moves, the observation moves
// with it and the error shrinks into the deadband, where it stops.
//
// Target: -14 LUFS short-term — the app's own metering convention
// (the loudness module's streaming-target line, Spotify/YouTube
// -14, is drawn at this level). All constants are named here so
// Jackson's field grading can retune them in one place.
class AutoTrimController {
public:
    static constexpr double kTargetLufs   = -14.0;  // short-term LUFS the meters are centred on
    static constexpr double kDeadbandDb   = 1.5;    // ± settle zone: inside, hold exactly
    static constexpr double kSlewDbPerSec = 1.0;    // max steering rate (gradual, never a jump)
    static constexpr double kConfirmSec   = 2.0;    // out-of-zone persistence required before steering
    static constexpr double kSilenceLufs  = -50.0;  // at/below: freeze (quiet intro, paused source)
    static constexpr double kTrimMinDb    = -48.0;  // the existing trim range (v0.20.3)
    static constexpr double kTrimMaxDb    = 48.0;

    void reset() { outTimeSec_ = 0; }

    // One UI tick. observedLufs is the post-trim short-term LUFS;
    // currentTrimDb is PresetState::trimDb. Returns the trim to
    // store (== currentTrimDb whenever holding or frozen).
    double update(double observedLufs, double currentTrimDb, double dtSec) {
        const double trim = clampTrim(currentTrimDb);
        if (dtSec <= 0) return trim;
        // Silence gate: near-silence (and the engine's -120 silence
        // value, and any NaN) freezes adjustment entirely — never
        // crank trim hunting for a signal that is not there. The
        // confirm timer resets too, so a loud return still has to
        // prove itself for the full window before anything moves.
        if (!(observedLufs > kSilenceLufs)) { outTimeSec_ = 0; return trim; }
        const double err = kTargetLufs - observedLufs;
        if (std::abs(err) <= kDeadbandDb) { outTimeSec_ = 0; return trim; } // settled: HOLD
        outTimeSec_ += dtSec;
        if (outTimeSec_ < kConfirmSec) return trim; // not proven persistent yet
        const double desired = clampTrim(trim + err);
        const double maxStep = kSlewDbPerSec * dtSec;
        const double step = std::clamp(desired - trim, -maxStep, maxStep);
        return clampTrim(trim + step); // at a clamp the step decays to exactly 0: sits, never oscillates
    }

    // True while an out-of-zone error is being confirmed or steered
    // (diagnostics/tests; the app does not surface it).
    bool confirming() const { return outTimeSec_ > 0; }

private:
    static double clampTrim(double v) { return std::clamp(v, kTrimMinDb, kTrimMaxDb); }
    double outTimeSec_ = 0;
};
} // namespace meterbar
