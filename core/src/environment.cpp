#include "ids/environment.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <stdexcept>
#include <vector>
#include "ids/math.h"

namespace ids {

static double smooth01(double e0, double e1, double x) {
    double t = clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

bool parseClockTime(const std::string& s, double& hours) {
    if (s.empty()) return false;
    char* end = nullptr;
    std::size_t colon = s.find(':');
    if (colon != std::string::npos) {
        long h = std::strtol(s.c_str(), &end, 10);
        if (end != s.c_str() + colon) return false;
        const char* m = s.c_str() + colon + 1;
        long mi = std::strtol(m, &end, 10);
        if (end == m || *end != 0 || h < 0 || h > 24 || mi < 0 || mi > 59) return false;
        hours = static_cast<double>(h) + static_cast<double>(mi) / 60.0;
    } else {
        double v = std::strtod(s.c_str(), &end);
        if (end == s.c_str() || *end != 0 || v < 0 || v > 24) return false;
        hours = v;
    }
    if (hours >= 24) hours = 0;
    return true;
}

std::string formatClockTime(double hours) {
    int m = static_cast<int>(std::floor(hours * 60.0 + 0.5)) % (24 * 60);
    if (m < 0) m += 24 * 60;
    char b[8]; std::snprintf(b, sizeof b, "%02d:%02d", m / 60, m % 60);
    return b;
}

void Environment::sunDirection(double& east, double& north, double& up) const {
    // Low-precision solar position (declination, equation of time, hour angle): good to a few
    // tenths of a degree, which is plenty for lighting and the sunset/sunrise times.
    const double N = static_cast<double>(dayOfYear);
    const double decl = deg2rad(23.44) * std::sin(2 * kPi * (284.0 + N) / 365.0);
    const double B = 2 * kPi * (N - 81.0) / 364.0;
    const double eotMin = 9.87 * std::sin(2 * B) - 7.53 * std::cos(B) - 1.5 * std::sin(B);
    const double solarH = timeOfDay + (4.0 * longitudeDeg - 60.0 * utcOffsetH + eotMin) / 60.0;
    const double H = deg2rad(15.0 * (solarH - 12.0));
    const double phi = deg2rad(latitudeDeg);
    up = std::sin(phi) * std::sin(decl) + std::cos(phi) * std::cos(decl) * std::cos(H);
    east = -std::cos(decl) * std::sin(H);
    north = std::sin(decl) * std::cos(phi) - std::cos(decl) * std::cos(H) * std::sin(phi);
    double l = std::sqrt(east * east + north * north + up * up);
    if (l > 1e-9) { east /= l; north /= l; up /= l; }
}

double Environment::sunElevationDeg() const {
    double e, n, u; sunDirection(e, n, u);
    return rad2deg(std::asin(clamp(u, -1.0, 1.0)));
}

double Environment::daylight() const { return smooth01(-6.0, 8.0, sunElevationDeg()); }

double Environment::visibilityM() const {
    double inv = 1.0 / 20000.0;
    if (fogM > 0) inv += 1.0 / std::max(5.0, fogM);
    if (hazeM > 0) inv += 1.0 / std::max(5.0, hazeM);
    if (rain > 0) inv += 1.0 / (6000.0 * std::exp(-3.3 * clamp(rain, 0.0, 1.0)));   // heavy rain: about 220 m
    return 1.0 / inv;
}

bool Environment::headlightsRequired() const { return sunElevationDeg() < 0.0 || visibilityM() < 300.0; }

double Environment::waterFilmMm() const {
    double w = clamp(wetness, 0.0, 1.0);
    return w * w * (0.2 + 2.8 * clamp(rain, 0.0, 1.0));
}

double Environment::nightLight() const {
    double cloud = 1.0 - 0.6 * clamp(rain * 2.0, 0.0, 1.0);          // rain cloud hides the moon and stars
    return clamp((0.1 + 0.9 * clamp(moonlight, 0.0, 1.0)) * cloud, 0.0, 1.0);
}

double Environment::stoppingSpeedKph(double d, double a, double tr) {
    if (d <= 0 || a <= 0) return 0;
    double v = -a * tr + std::sqrt(a * a * tr * tr + 2 * a * d);
    return v * 3.6;
}

void Environment::step(double dt) {
    if (timeRate != 0) {
        timeOfDay += timeRate * dt / 3600.0;
        timeOfDay = std::fmod(timeOfDay, 24.0);
        if (timeOfDay < 0) timeOfDay += 24.0;
    }
    double r = clamp(rain, 0.0, 1.0);
    if (r > 0) {
        double target = std::min(1.0, 0.55 + r);           // drizzle keeps the road damp, rain soaks it
        if (wetness < target) wetness = std::min(target, wetness + (0.004 + 0.03 * r) * dt);
    }
    if (roadDries && (r <= 0 || wetness > std::min(1.0, 0.55 + r)) && wetness > 0) {
        double sun = std::max(0.0, std::sin(deg2rad(std::max(0.0, sunElevationDeg()))));
        double rate = 0.0008 + 0.0025 * sun + (hazeM > 0 ? 0.001 : 0.0);   // harmattan air is very dry
        wetness = std::max(0.0, wetness - rate * dt);
    }
}

const char* Environment::presetNames() {
    return "day dawn dusk night clear drizzle rain storm fog dense_fog harmattan dense_harmattan wet dry moonless half_moon full_moon dry_season rainy_season no_season";
}

bool Environment::applyPreset(const std::string& n) {
    if (n == "day" || n == "noon") timeOfDay = 12.0;
    else if (n == "dawn") timeOfDay = 6.33;
    else if (n == "dusk") timeOfDay = 18.25;
    else if (n == "night") timeOfDay = 21.5;
    else if (n == "clear") { rain = 0; fogM = 0; hazeM = 0; }
    else if (n == "drizzle") { rain = 0.15; wetness = std::max(wetness, 0.5); }
    else if (n == "rain") { rain = 0.45; wetness = std::max(wetness, 0.8); }
    else if (n == "storm" || n == "heavy_rain") { rain = 1.0; wetness = 1.0; }
    else if (n == "fog") fogM = 150;
    else if (n == "dense_fog") fogM = 50;
    else if (n == "harmattan") hazeM = 800;
    else if (n == "dense_harmattan") hazeM = 250;
    else if (n == "wet") { wetness = 1.0; roadDries = false; }
    else if (n == "dry") { wetness = 0.0; roadDries = true; }
    else if (n == "moonless") moonlight = 0.0;
    else if (n == "half_moon") moonlight = 0.5;
    else if (n == "full_moon") moonlight = 1.0;
    else if (n == "dry_season") { season = Season::Dry; floodM = 0; }
    else if (n == "rainy_season") season = Season::Rainy;
    else if (n == "no_season") { season = Season::None; floodM = 0; }
    else return false;
    return true;
}

bool Environment::apply(const std::string& args, std::string* error) {
    Environment e = *this;
    std::vector<std::string> tok;
    { std::istringstream is(args); std::string t; while (is >> t) tok.push_back(t); }
    auto fail = [&](const std::string& m) { if (error) *error = m; return false; };
    auto isNum = [](const std::string& v) { char* end = nullptr; std::strtod(v.c_str(), &end); return !v.empty() && *end == 0; };
    std::size_t i = 0;
    // value of a key: the next token as a number in [lo, hi]
    auto number = [&](double lo, double hi, double& out) {
        if (i >= tok.size() || !isNum(tok[i])) return false;
        double d = std::strtod(tok[i].c_str(), nullptr);
        if (!(d >= lo && d <= hi)) return false;
        out = d; ++i; return true;
    };
    auto onOff = [&](bool& out) {
        if (i >= tok.size() || (tok[i] != "on" && tok[i] != "off")) return false;
        out = tok[i++] == "on"; return true;
    };
    if (tok.empty()) return fail("weather: nothing to change");
    while (i < tok.size()) {
        std::string k = tok[i++];
        bool hasNum = i < tok.size() && isNum(tok[i]);
        if (k == "time") {
            if (i >= tok.size() || !parseClockTime(tok[i], e.timeOfDay)) return fail("time: give HH:MM (00:00 to 23:59)");
            ++i;
        } else if (k == "rate") { if (!number(0, 3600, e.timeRate)) return fail("rate: 0 (frozen) to 3600"); }
        else if (k == "day_of_year") { double d; if (!number(1, 366, d)) return fail("day_of_year: 1 to 366"); e.dayOfYear = static_cast<int>(d); }
        else if (k == "rain" && hasNum) { if (!number(0, 1, e.rain)) return fail("rain: 0 (none) to 1 (storm)"); }
        else if (k == "fog" && hasNum) { if (!number(0, 20000, e.fogM)) return fail("fog: visibility in metres, 0 = no fog"); if (e.fogM > 0) e.fogM = std::max(20.0, e.fogM); }
        else if (k == "haze" && hasNum) { if (!number(0, 20000, e.hazeM)) return fail("haze: visibility in metres, 0 = no haze"); if (e.hazeM > 0) e.hazeM = std::max(20.0, e.hazeM); }
        else if (k == "haze") { e.applyPreset("harmattan"); }
        else if (k == "season") {
            if (i >= tok.size() || !seasonFromName(tok[i], e.season)) return fail("season: dry, rainy or none");
            ++i;
        }
        else if (k == "flood") { if (!number(0, 5, e.floodM)) return fail("flood: stage in metres above the river water line, 0 (none) to 5"); }
        else if (k == "moon") { if (!number(0, 1, e.moonlight)) return fail("moon: 0 (moonless) to 1 (full moon)"); }
        else if (k == "wetness") { if (!number(0, 1, e.wetness)) return fail("wetness: 0 (dry) to 1 (soaked)"); }
        else if (k == "drying") { if (!onOff(e.roadDries)) return fail("drying: on or off"); }
        else if (k == "lights" || k == "street_lights") { if (!onOff(e.streetLights)) return fail("street_lights: on or off"); }
        else if (k == "preset") { if (i >= tok.size() || !e.applyPreset(tok[i])) return fail("unknown preset (" + std::string(presetNames()) + ")"); ++i; }
        else if (!e.applyPreset(k)) return fail("unknown weather setting '" + k + "' (time, rate, rain, fog, haze, moon, wetness, drying, street_lights, season, flood or a preset: " + presetNames() + ")");
    }
    *this = e;
    return true;
}

Environment Environment::fromJson(const Json& j) {
    Environment e;
    if (!j.isObject()) return e;
    if (j.has("preset")) {
        std::istringstream is(j["preset"].str());
        std::string p;
        while (is >> p) if (!e.applyPreset(p)) throw std::runtime_error("environment: unknown preset '" + p + "'");
    }
    if (j.has("time")) {
        const Json& t = j["time"];
        double h = 12;
        if (t.isNumber()) h = t.num();
        else if (!parseClockTime(t.str(), h)) throw std::runtime_error("environment: time must be \"HH:MM\"");
        e.timeOfDay = std::fmod(clamp(h, 0.0, 24.0), 24.0);
    }
    e.timeRate = clamp(j.get("time_rate", e.timeRate), 0.0, 3600.0);
    e.dayOfYear = static_cast<int>(clamp(j.get("day_of_year", static_cast<double>(e.dayOfYear)), 1.0, 366.0));
    e.latitudeDeg = j.get("latitude", e.latitudeDeg);
    e.longitudeDeg = j.get("longitude", e.longitudeDeg);
    e.utcOffsetH = j.get("utc_offset_h", e.utcOffsetH);
    e.rain = clamp(j.get("rain", e.rain), 0.0, 1.0);
    e.fogM = j.get("fog_m", e.fogM); if (e.fogM > 0) e.fogM = std::max(20.0, e.fogM);
    e.hazeM = j.get("haze_m", e.hazeM); if (e.hazeM > 0) e.hazeM = std::max(20.0, e.hazeM);
    if (j.has("wetness")) e.wetness = clamp(j["wetness"].num(), 0.0, 1.0);
    else if (e.rain > 0) e.wetness = std::max(e.wetness, std::min(1.0, 0.55 + e.rain));   // it has been raining for a while
    e.roadDries = j.getBool("road_dries", e.roadDries);
    e.streetLights = j.getBool("street_lights", e.streetLights);
    e.moonlight = clamp(j.get("moon", e.moonlight), 0.0, 1.0);
    if (j.has("season") && !seasonFromName(j["season"].str(), e.season)) throw std::runtime_error("environment: season must be dry, rainy or none");
    e.floodM = clamp(j.get("flood_m", e.floodM), 0.0, 5.0);
    return e;
}

static double r2(double v, double k) { return std::round(v * k) / k; }

Json Environment::toJson() const {
    Json j = Json::object();
    j["time"] = formatClockTime(timeOfDay);
    j["time_h"] = r2(timeOfDay, 1000);
    j["time_rate"] = timeRate;
    j["day_of_year"] = dayOfYear;
    j["rain"] = r2(rain, 100);
    j["fog_m"] = r2(fogM, 1);
    j["haze_m"] = r2(hazeM, 1);
    j["wetness"] = r2(wetness, 100);
    j["road_dries"] = roadDries;
    j["street_lights"] = streetLights;
    j["moon"] = r2(moonlight, 100);
    j["season"] = seasonName(season);
    j["flood_m"] = r2(floodM, 100);
    j["sun_elevation_deg"] = r2(sunElevationDeg(), 10);
    j["daylight"] = r2(daylight(), 100);
    j["visibility_m"] = r2(visibilityM(), 1);
    j["water_film_mm"] = r2(waterFilmMm(), 100);
    j["headlights_required"] = headlightsRequired();
    j["summary"] = summary();
    return j;
}

std::string Environment::summary() const {
    std::string s = formatClockTime(timeOfDay);
    double el = sunElevationDeg();
    s += el < -6 ? " (night)" : el < 0 ? " (twilight)" : el < 8 ? " (low sun)" : "";
    if (rain > 0) s += rain < 0.25 ? ", drizzle" : rain < 0.7 ? ", rain" : ", heavy rain";
    if (fogM > 0) s += fogM < 100 ? ", dense fog" : ", fog";
    if (hazeM > 0) s += hazeM < 400 ? ", dense harmattan haze" : ", harmattan haze";
    double v = visibilityM();
    if (v < 5000) { char b[48]; std::snprintf(b, sizeof b, ", visibility %.0f m", v >= 1000 ? std::round(v / 100) * 100 : std::round(v / 10) * 10); s += b; }
    if (el < -6) s += moonlight >= 0.7 ? ", bright moon" : moonlight >= 0.3 ? ", moonlight" : moonlight > 0 ? ", faint moon" : "";
    if (wetness >= 0.5) s += ", wet road"; else if (wetness > 0.1) s += ", damp road";
    if (season == Season::Dry) s += ", dry season";
    else if (season == Season::Rainy) s += ", rainy season";
    if (floodM > 0) { char b[40]; std::snprintf(b, sizeof b, ", flood stage %.1f m", floodM); s += b; }
    if (timeRate > 0) { char b[32]; std::snprintf(b, sizeof b, ", clock x%g", timeRate); s += b; }
    return s;
}

bool Environment::isDefault() const {
    Environment d;
    return timeOfDay == d.timeOfDay && timeRate == 0 && rain == 0 && fogM == 0 && hazeM == 0 && wetness == 0 &&
           season == Season::None && floodM == 0;
}

std::uint64_t Environment::hash() const {
    std::uint64_t h = 1469598103934665603ULL;
    auto mix = [&](double v) { std::uint64_t u; std::memcpy(&u, &v, 8); for (int i = 0; i < 8; ++i) { h ^= (u >> (i * 8)) & 0xFF; h *= 1099511628211ULL; } };
    mix(timeOfDay); mix(timeRate); mix(rain); mix(fogM); mix(hazeM); mix(wetness); mix(static_cast<double>(dayOfYear));
    if (moonlight != 0) mix(moonlight);   // only when set, so older recordings keep their hash
    if (season != Season::None) mix(10.0 + static_cast<double>(season));
    if (floodM != 0) mix(floodM);
    return h;
}

}  // namespace ids
