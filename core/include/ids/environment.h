// IDS Engine - driving conditions: time of day (sun position, darkness), rain, fog, harmattan
// dust haze and road wetness.
//
// The environment is part of the simulation state. It changes only through the lesson file, the
// instructor command "weather ..." (recorded like every other command) and its own deterministic
// step at the 100 Hz control rate (clock and road drying), so a replay reproduces the conditions,
// the grip and the scoring exactly.
//
// Physics: road wetness scales tyre grip between dry and the surface's wet friction (terrain.h),
// and standing water on sealed roads (heavy rain) adds speed-dependent aquaplaning in the tyre
// contact (vehicle.cpp). Visibility (fog, haze, rain) and darkness feed the AI traffic (lower
// speeds, longer gaps, headlights) and the scoring of light use and speed for the conditions.
#pragma once
#include <cstdint>
#include <string>
#include "ids/json.h"
#include "ids/seasons.h"

namespace ids {

struct Environment {
    // ---- settings (lesson "environment" block, instructor "weather" command)
    double timeOfDay = 12.0;          // local clock time [h], 0..24
    double timeRate = 0.0;            // clock speed: 0 = frozen (default), 1 = real time, 60 = a minute per second
    int dayOfYear = 345;              // sun path (345 = 11 December)
    double latitudeDeg = 10.52, longitudeDeg = 7.44, utcOffsetH = 1.0;   // Kaduna, West Africa Time
    double rain = 0.0;                // intensity 0..1 (0.15 drizzle, 0.45 rain, 1 tropical storm)
    double fogM = 0.0;                // visibility in fog [m]; 0 = no fog
    double hazeM = 0.0;               // visibility in harmattan dust haze [m]; 0 = no haze
    double wetness = 0.0;             // road water 0 dry .. 1 soaked (state: follows the rain)
    bool roadDries = true;            // a wet road dries when the rain stops (off for fixed "wet" lessons)
    bool streetLights = true;         // street lights where the map has them switch on at dusk
    double moonlight = 0.0;           // moonlight at night 0 (moonless, starlight only) .. 1 (full moon high in a
                                      // clear sky); set by the lesson or instructor, cut by cloud and rain
    Season season = Season::None;     // dry season (loose sand on sandy soil) / rainy season (soaked ground, mud)
    double floodM = 0.0;              // flood stage above the drainage water line [m] (HAND model, docs/SEASONS.md); 0 = none

    // ---- derived values (pure functions of the settings)
    double sunElevationDeg() const;
    void sunDirection(double& east, double& north, double& up) const;   // unit vector towards the sun
    double daylight() const;          // 0 night .. 1 full daylight (civil twilight in between)
    bool headlightsRequired() const;  // sunset to sunrise, or visibility under 300 m
    double visibilityM() const;       // meteorological visibility (fog, haze, rain), 20 km when clear
    double waterFilmMm() const;       // standing water on sealed roads [mm]
    bool streetLightsOn() const { return streetLights && sunElevationDeg() < 2.0; }
    // Natural night light 0..1 (moon through the cloud; starlight alone is about 0.1): drives the
    // night-vision range and how much an unlit road shows.
    double nightLight() const;

    // Highest speed at which a vehicle can stop within `distance` metres (reaction time, then
    // constant deceleration). Used for "speed for the conditions" (driver and AI).
    static double stoppingSpeedKph(double distance, double decel, double reaction);

    // One control tick: advance the clock and let the road wet or dry.
    void step(double dt);

    // "weather ..." arguments: key/value pairs and preset names, e.g. "time 21:30 rain 0.5",
    // "night rain", "fog 120", "clear". Returns false (and leaves the state unchanged) on error.
    bool apply(const std::string& args, std::string* error = nullptr);
    bool applyPreset(const std::string& name);
    static const char* presetNames();  // for help text

    static Environment fromJson(const Json& j);   // lesson "environment" block (missing keys keep defaults)
    Json toJson() const;                           // settings and derived values (instructor info)
    std::string summary() const;                   // "21:30, moderate rain, visibility 600 m, wet road"
    bool isDefault() const;                        // noon, dry and clear (older lessons and recordings)
    std::uint64_t hash() const;
};

// Parses "21:30", "6:05" or "21.5" into hours; returns false for anything else.
bool parseClockTime(const std::string& s, double& hours);
std::string formatClockTime(double hours);

}  // namespace ids
