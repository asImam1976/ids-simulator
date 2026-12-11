// IDS Engine - ASAM OpenDRIVE reader/writer and reference-line geometry evaluation.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include "ids/roadnet.h"

namespace ids {
namespace odr {

namespace {

// Point and first derivative of a poly3/paramPoly3 curve in local coordinates at parameter p.
void curveLocal(const Geometry& g, double p, double& u, double& v, double& du, double& dv) {
    if (g.kind == Geometry::Kind::Poly3) {
        u = p; du = 1;
        v = g.a + p * (g.b + p * (g.c + p * g.d));
        dv = g.b + p * (2 * g.c + 3 * p * g.d);
    } else {
        u = g.aU + p * (g.bU + p * (g.cU + p * g.dU));
        v = g.aV + p * (g.bV + p * (g.cV + p * g.dV));
        du = g.bU + p * (2 * g.cU + 3 * p * g.dU);
        dv = g.bV + p * (2 * g.cV + 3 * p * g.dV);
    }
}

constexpr int kTableN = 256;

double paramMax(const Geometry& g) {
    if (g.kind == Geometry::Kind::ParamPoly3 && g.normalized) return 1.0;
    return std::max(g.length, 1e-9) * (g.kind == Geometry::Kind::Poly3 ? 1.0 : 1.0);
}

void buildTable(const Geometry& g) {
    if (!g.lenTable.empty()) return;
    g.lenTable.assign(kTableN + 1, 0.0);
    double pm = paramMax(g);
    double pu, pv, du, dv;
    curveLocal(g, 0, pu, pv, du, dv);
    for (int i = 1; i <= kTableN; ++i) {
        double p = pm * i / kTableN, u, v;
        curveLocal(g, p, u, v, du, dv);
        g.lenTable[static_cast<std::size_t>(i)] = g.lenTable[static_cast<std::size_t>(i - 1)] + std::hypot(u - pu, v - pv);
        pu = u; pv = v;
    }
}

// Parameter p at arc length ds along a poly3/paramPoly3 curve.
double paramAt(const Geometry& g, double ds) {
    buildTable(g);
    double pm = paramMax(g);
    const auto& L = g.lenTable;
    if (ds <= 0) return 0;
    if (ds >= L.back()) return pm;
    auto it = std::upper_bound(L.begin(), L.end(), ds);
    std::size_t i = static_cast<std::size_t>(it - L.begin());
    double l0 = L[i - 1], l1 = L[i];
    double f = l1 > l0 ? (ds - l0) / (l1 - l0) : 0;
    return pm * (static_cast<double>(i - 1) + f) / kTableN;
}

double unitToKph(double v, const std::string& unit) {
    if (unit == "mph") return v * 1.609344;
    if (unit == "m/s") return v * 3.6;
    return v;  // km/h (default)
}

std::string trim(const std::string& s) {
    std::size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

template <class T> const T* lastAtOrBefore(const std::vector<T>& v, double s) {
    const T* r = nullptr;
    for (auto& e : v) { if (e.s <= s + 1e-9) r = &e; else break; }
    if (!r && !v.empty()) r = &v.front();
    return r;
}

Poly3 polyFrom(const XmlNode& n, const char* sKey) {
    Poly3 p; p.s = n.num(sKey, 0); p.a = n.num("a"); p.b = n.num("b"); p.c = n.num("c"); p.d = n.num("d"); return p;
}

Lane laneFrom(const XmlNode& n) {
    Lane l;
    l.id = static_cast<int>(n.integer("id", 0));
    l.type = n.attr("type", "driving");
    for (auto* w : n.all("width")) l.widths.push_back(polyFrom(*w, "sOffset"));
    if (l.widths.empty()) {
        for (auto* b : n.all("border")) l.widths.push_back(polyFrom(*b, "sOffset"));
        l.border = !l.widths.empty();
    }
    std::sort(l.widths.begin(), l.widths.end(), [](const Poly3& a, const Poly3& b) { return a.s < b.s; });
    for (auto* sp : n.all("speed")) l.speeds.push_back({sp->num("sOffset", 0), unitToKph(sp->num("max", 0), sp->attr("unit", "km/h"))});
    if (auto* m = n.child("material")) l.material = m->attr("surface", "");
    return l;
}

void fmt(std::string& o, const char* f, double v) { char b[64]; std::snprintf(b, sizeof b, f, v); o += b; }
std::string g12(double v) { char b[40]; std::snprintf(b, sizeof b, "%.12g", v); return b; }

}  // namespace

void Geometry::pose(double ds, double& px, double& py, double& phdg) const {
    ds = clamp(ds, 0.0, length);
    double ch = std::cos(hdg), sh = std::sin(hdg);
    switch (kind) {
        case Kind::Line:
            px = x + ds * ch; py = y + ds * sh; phdg = hdg; return;
        case Kind::Arc: {
            double k = curvature;
            if (std::fabs(k) < 1e-12) { px = x + ds * ch; py = y + ds * sh; phdg = hdg; return; }
            phdg = hdg + k * ds;
            px = x + (std::sin(phdg) - sh) / k;
            py = y + (ch - std::cos(phdg)) / k;
            return;
        }
        case Kind::Spiral: {
            // theta(s) = hdg + k0 s + 0.5 dk s^2 ; integrate with composite Simpson.
            double dk = length > 0 ? (curvEnd - curvStart) / length : 0;
            int n = std::max(2, static_cast<int>(std::ceil(ds / 0.25)));
            if (n % 2) ++n;
            double h = ds / n, sx = 0, sy = 0;
            for (int i = 0; i <= n; ++i) {
                double s = i * h, th = hdg + curvStart * s + 0.5 * dk * s * s;
                double w = (i == 0 || i == n) ? 1 : (i % 2 ? 4 : 2);
                sx += w * std::cos(th); sy += w * std::sin(th);
            }
            px = x + sx * h / 3; py = y + sy * h / 3;
            phdg = hdg + curvStart * ds + 0.5 * dk * ds * ds;
            return;
        }
        case Kind::Poly3:
        case Kind::ParamPoly3: {
            double p = paramAt(*this, ds), u, v, du, dv;
            curveLocal(*this, p, u, v, du, dv);
            px = x + u * ch - v * sh; py = y + u * sh + v * ch;
            phdg = hdg + std::atan2(dv, du);
            return;
        }
    }
}

double Geometry::curvatureAt(double ds) const {
    switch (kind) {
        case Kind::Line: return 0;
        case Kind::Arc: return curvature;
        case Kind::Spiral: return curvStart + (length > 0 ? (curvEnd - curvStart) * clamp(ds, 0.0, length) / length : 0);
        default: {
            double p = paramAt(*this, ds), u, v, du, dv;
            curveLocal(*this, p, u, v, du, dv);
            double ddu, ddv;
            if (kind == Kind::Poly3) { ddu = 0; ddv = 2 * c + 6 * d * p; }
            else { ddu = 2 * cU + 6 * dU * p; ddv = 2 * cV + 6 * dV * p; }
            double den = std::pow(du * du + dv * dv, 1.5);
            return den > 1e-12 ? (du * ddv - dv * ddu) / den : 0;
        }
    }
}

void Road::refPose(double s, double& x, double& y, double& hdg) const {
    if (plan.empty()) { x = y = hdg = 0; return; }
    const Geometry* g = lastAtOrBefore(plan, s);
    g->pose(s - g->s, x, y, hdg);
}
double Road::curvatureAt(double s) const {
    if (plan.empty()) return 0;
    const Geometry* g = lastAtOrBefore(plan, s);
    return g->curvatureAt(s - g->s);
}
double Road::elevationAt(double s) const {
    const Poly3* p = lastAtOrBefore(elevation, s);
    return p ? p->eval(s - p->s) : 0;
}
double Road::laneOffsetAt(double s) const {
    const Poly3* p = lastAtOrBefore(laneOffset, s);
    return p ? p->eval(s - p->s) : 0;
}

static double laneWidthAt(const Lane& l, double ds) {
    const Poly3* p = lastAtOrBefore(l.widths, ds);
    return p ? p->eval(ds - p->s) : 0;
}

void Road::laneEdges(std::size_t sec, double s, std::vector<std::pair<double, double>>& left,
                     std::vector<std::pair<double, double>>& right) const {
    left.clear(); right.clear();
    const LaneSection& ls = sections[sec];
    double ds = s - ls.s, off = laneOffsetAt(s);
    double t = off;
    for (auto& l : ls.left) {
        double outer = l.border ? off + laneWidthAt(l, ds) : t + std::max(0.0, laneWidthAt(l, ds));
        left.push_back({t, outer}); t = outer;
    }
    t = off;
    for (auto& l : ls.right) {
        double outer = l.border ? off + laneWidthAt(l, ds) : t - std::max(0.0, laneWidthAt(l, ds));
        right.push_back({t, outer}); t = outer;
    }
}

Network parse(const XmlNode& root) {
    if (root.name != "OpenDRIVE") throw std::runtime_error("not an OpenDRIVE document (root <" + root.name + ">)");
    Network net;
    if (auto* h = root.child("header")) {
        net.name = h->attr("name", net.name);
        if (auto* g = h->child("geoReference")) net.geoReference = trim(g->text);
        if (auto* o = h->child("offset")) { net.offX = o->num("x"); net.offY = o->num("y"); net.offZ = o->num("z"); net.offHdg = o->num("hdg"); }
        for (auto* u : h->all("userData")) {
            if (u->attr("code") == "ids:attribution") net.attribution = u->attr("value");
            if (u->attr("code") == "ids:source") net.source = u->attr("value");
        }
    }
    for (auto* rn : root.all("road")) {
        Road r;
        r.id = rn->attr("id", std::to_string(net.roads.size()));
        r.name = rn->attr("name");
        r.junction = rn->attr("junction", "-1");
        r.length = rn->num("length", 0);
        r.rule = rn->attr("rule", "RHT");
        for (auto* t : rn->all("type")) {
            TypeRecord tr; tr.s = t->num("s", 0); tr.type = t->attr("type", "town");
            if (auto* sp = t->child("speed")) tr.speedKph = unitToKph(sp->num("max", 0), sp->attr("unit", "km/h"));
            r.types.push_back(tr);
        }
        if (auto* pv = rn->child("planView")) {
            for (auto* gn : pv->all("geometry")) {
                Geometry g;
                g.s = gn->num("s"); g.x = gn->num("x"); g.y = gn->num("y"); g.hdg = gn->num("hdg"); g.length = gn->num("length");
                if (auto* c = gn->child("arc")) { g.kind = Geometry::Kind::Arc; g.curvature = c->num("curvature"); }
                else if (auto* sp = gn->child("spiral")) { g.kind = Geometry::Kind::Spiral; g.curvStart = sp->num("curvStart"); g.curvEnd = sp->num("curvEnd"); }
                else if (auto* p3 = gn->child("poly3")) { g.kind = Geometry::Kind::Poly3; g.a = p3->num("a"); g.b = p3->num("b"); g.c = p3->num("c"); g.d = p3->num("d"); }
                else if (auto* pp = gn->child("paramPoly3")) {
                    g.kind = Geometry::Kind::ParamPoly3;
                    g.aU = pp->num("aU"); g.bU = pp->num("bU"); g.cU = pp->num("cU"); g.dU = pp->num("dU");
                    g.aV = pp->num("aV"); g.bV = pp->num("bV"); g.cV = pp->num("cV"); g.dV = pp->num("dV");
                    g.normalized = pp->attr("pRange", "arcLength") == "normalized";
                }
                r.plan.push_back(g);
            }
            std::sort(r.plan.begin(), r.plan.end(), [](const Geometry& a, const Geometry& b) { return a.s < b.s; });
        }
        if (r.length <= 0 && !r.plan.empty()) r.length = r.plan.back().s + r.plan.back().length;
        if (auto* ep = rn->child("elevationProfile"))
            for (auto* e : ep->all("elevation")) r.elevation.push_back(polyFrom(*e, "s"));
        std::sort(r.elevation.begin(), r.elevation.end(), [](const Poly3& a, const Poly3& b) { return a.s < b.s; });
        if (auto* lanes = rn->child("lanes")) {
            for (auto* lo : lanes->all("laneOffset")) r.laneOffset.push_back(polyFrom(*lo, "s"));
            std::sort(r.laneOffset.begin(), r.laneOffset.end(), [](const Poly3& a, const Poly3& b) { return a.s < b.s; });
            for (auto* sn : lanes->all("laneSection")) {
                LaneSection ls; ls.s = sn->num("s", 0);
                if (auto* l = sn->child("left")) for (auto* ln : l->all("lane")) ls.left.push_back(laneFrom(*ln));
                if (auto* rr = sn->child("right")) for (auto* ln : rr->all("lane")) ls.right.push_back(laneFrom(*ln));
                std::sort(ls.left.begin(), ls.left.end(), [](const Lane& a, const Lane& b) { return a.id < b.id; });
                std::sort(ls.right.begin(), ls.right.end(), [](const Lane& a, const Lane& b) { return a.id > b.id; });
                r.sections.push_back(std::move(ls));
            }
            std::sort(r.sections.begin(), r.sections.end(), [](const LaneSection& a, const LaneSection& b) { return a.s < b.s; });
        }
        if (auto* sg = rn->child("signals")) {
            for (auto* sn : sg->all("signal")) {
                Signal g;
                g.id = sn->attr("id", r.id + "_sig" + std::to_string(r.signals.size()));
                g.name = sn->attr("name");
                g.s = sn->num("s", 0); g.t = sn->num("t", 0); g.zOffset = sn->num("zOffset", 0); g.height = sn->num("height", 0);
                g.orientation = sn->attr("orientation", "+");
                std::string dyn = sn->attr("dynamic", "no");
                g.dynamic = dyn == "yes" || dyn == "true";
                g.country = sn->attr("country", "OpenDRIVE");
                g.type = sn->attr("type", "-1"); g.subtype = sn->attr("subtype", "-1");
                g.value = sn->num("value", 0); g.unit = sn->attr("unit");
                if (g.unit == "mph") g.value *= 1.609344;
                else if (g.unit == "m/s") g.value *= 3.6;
                for (auto* u : sn->all("userData")) if (u->attr("code") == "ids:source") g.source = u->attr("value");
                r.signals.push_back(g);
            }
        }
        net.roads.push_back(std::move(r));
    }
    for (auto* cn : root.all("controller")) {
        Controller c;
        c.id = cn->attr("id"); c.name = cn->attr("name");
        for (auto* k : cn->all("control")) c.signalIds.push_back(k->attr("signalId"));
        if (!c.id.empty()) net.controllers.push_back(c);
    }
    return net;
}

std::string signalKind(const Signal& s) {
    if (s.dynamic || s.type.rfind("1000", 0) == 0) return "signal";
    if (s.type == "206") return "stop";
    if (s.type == "205") return "give_way";
    if (s.type == "267") return "no_entry";
    if (s.type == "274") return "speed_limit";
    if (s.type == "350" || s.type == "293") return "ped_crossing";
    std::string n = s.name;
    for (auto& ch : n) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (n.find("stop") != std::string::npos) return "stop";
    if (n.find("give way") != std::string::npos || n.find("yield") != std::string::npos) return "give_way";
    if (n.find("no entry") != std::string::npos) return "no_entry";
    if (n.find("speed limit") != std::string::npos) return "speed_limit";
    if (n.find("crossing") != std::string::npos) return "ped_crossing";
    return "";
}

std::string signalTypeFor(const std::string& kind) {
    if (kind == "signal") return "1000001";
    if (kind == "stop") return "206";
    if (kind == "give_way") return "205";
    if (kind == "no_entry") return "267";
    if (kind == "speed_limit") return "274";
    if (kind == "ped_crossing") return "350";
    return "-1";
}

Network loadFile(const std::string& path) {
    auto root = loadXmlFile(path);
    return parse(*root);
}

std::string toXodr(const Network& net) {
    std::string o;
    o += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<OpenDRIVE>\n";
    o += "  <header revMajor=\"1\" revMinor=\"6\" name=\"" + xmlEscape(net.name) + "\" version=\"1\" vendor=\"IDS Engine\">\n";
    if (!net.geoReference.empty()) o += "    <geoReference><![CDATA[" + net.geoReference + "]]></geoReference>\n";
    if (net.offX != 0 || net.offY != 0 || net.offZ != 0 || net.offHdg != 0)
        o += "    <offset x=\"" + g12(net.offX) + "\" y=\"" + g12(net.offY) + "\" z=\"" + g12(net.offZ) + "\" hdg=\"" + g12(net.offHdg) + "\"/>\n";
    if (!net.source.empty()) o += "    <userData code=\"ids:source\" value=\"" + xmlEscape(net.source) + "\"/>\n";
    if (!net.attribution.empty()) o += "    <userData code=\"ids:attribution\" value=\"" + xmlEscape(net.attribution) + "\"/>\n";
    o += "  </header>\n";
    auto poly = [&](const char* tag, const char* sKey, const Poly3& p, const char* ind) {
        o += std::string(ind) + "<" + tag + " " + sKey + "=\"" + g12(p.s) + "\" a=\"" + g12(p.a) + "\" b=\"" + g12(p.b) + "\" c=\"" + g12(p.c) + "\" d=\"" + g12(p.d) + "\"/>\n";
    };
    for (auto& r : net.roads) {
        o += "  <road name=\"" + xmlEscape(r.name) + "\" length=\"" + g12(r.length) + "\" id=\"" + xmlEscape(r.id) + "\" junction=\"" + xmlEscape(r.junction) + "\"";
        if (r.rule != "RHT") o += " rule=\"" + r.rule + "\"";
        o += ">\n";
        for (auto& t : r.types) {
            o += "    <type s=\"" + g12(t.s) + "\" type=\"" + xmlEscape(t.type) + "\"";
            if (t.speedKph > 0) o += ">\n      <speed max=\"" + g12(t.speedKph) + "\" unit=\"km/h\"/>\n    </type>\n";
            else o += "/>\n";
        }
        o += "    <planView>\n";
        for (auto& g : r.plan) {
            o += "      <geometry s=\"" + g12(g.s) + "\" x=\"" + g12(g.x) + "\" y=\"" + g12(g.y) + "\" hdg=\"" + g12(g.hdg) + "\" length=\"" + g12(g.length) + "\">\n        ";
            switch (g.kind) {
                case Geometry::Kind::Line: o += "<line/>"; break;
                case Geometry::Kind::Arc: o += "<arc curvature=\"" + g12(g.curvature) + "\"/>"; break;
                case Geometry::Kind::Spiral: o += "<spiral curvStart=\"" + g12(g.curvStart) + "\" curvEnd=\"" + g12(g.curvEnd) + "\"/>"; break;
                case Geometry::Kind::Poly3: o += "<poly3 a=\"" + g12(g.a) + "\" b=\"" + g12(g.b) + "\" c=\"" + g12(g.c) + "\" d=\"" + g12(g.d) + "\"/>"; break;
                case Geometry::Kind::ParamPoly3:
                    o += "<paramPoly3 aU=\"" + g12(g.aU) + "\" bU=\"" + g12(g.bU) + "\" cU=\"" + g12(g.cU) + "\" dU=\"" + g12(g.dU) +
                         "\" aV=\"" + g12(g.aV) + "\" bV=\"" + g12(g.bV) + "\" cV=\"" + g12(g.cV) + "\" dV=\"" + g12(g.dV) +
                         "\" pRange=\"" + (g.normalized ? "normalized" : "arcLength") + "\"/>";
                    break;
            }
            o += "\n      </geometry>\n";
        }
        o += "    </planView>\n    <elevationProfile>\n";
        for (auto& e : r.elevation) poly("elevation", "s", e, "      ");
        o += "    </elevationProfile>\n    <lateralProfile/>\n    <lanes>\n";
        for (auto& lo : r.laneOffset) poly("laneOffset", "s", lo, "      ");
        for (auto& ls : r.sections) {
            o += "      <laneSection s=\"" + g12(ls.s) + "\">\n";
            auto side = [&](const char* tag, const std::vector<Lane>& lanes, bool reverse) {
                if (lanes.empty()) return;
                o += std::string("        <") + tag + ">\n";
                std::vector<const Lane*> order;
                for (auto& l : lanes) order.push_back(&l);
                if (reverse) std::reverse(order.begin(), order.end());
                for (auto* l : order) {
                    o += "          <lane id=\"" + std::to_string(l->id) + "\" type=\"" + xmlEscape(l->type) + "\" level=\"false\">\n";
                    for (auto& w : l->widths) poly(l->border ? "border" : "width", "sOffset", w, "            ");
                    if (!l->material.empty()) o += "            <material sOffset=\"0\" surface=\"" + xmlEscape(l->material) + "\" friction=\"" + std::string(l->material == "asphalt" || l->material == "concrete" ? "1.0" : "0.6") + "\" roughness=\"0\"/>\n";
                    for (auto& sp : l->speeds) o += "            <speed sOffset=\"" + g12(sp.sOffset) + "\" max=\"" + g12(sp.kph) + "\" unit=\"km/h\"/>\n";
                    o += "          </lane>\n";
                }
                o += std::string("        </") + tag + ">\n";
            };
            side("left", ls.left, true);  // outermost first, by convention
            o += "        <center>\n          <lane id=\"0\" type=\"none\" level=\"false\"/>\n        </center>\n";
            side("right", ls.right, false);
            o += "      </laneSection>\n";
        }
        o += "    </lanes>\n";
        if (!r.signals.empty()) {
            o += "    <signals>\n";
            for (auto& g : r.signals) {
                o += "      <signal s=\"" + g12(g.s) + "\" t=\"" + g12(g.t) + "\" id=\"" + xmlEscape(g.id) + "\" name=\"" + xmlEscape(g.name) +
                     "\" dynamic=\"" + (g.dynamic ? "yes" : "no") + "\" orientation=\"" + xmlEscape(g.orientation) + "\" zOffset=\"" + g12(g.zOffset) +
                     "\" country=\"" + xmlEscape(g.country) + "\" type=\"" + xmlEscape(g.type) + "\" subtype=\"" + xmlEscape(g.subtype) + "\"";
                if (g.value > 0) o += " value=\"" + g12(g.value) + "\" unit=\"km/h\"";
                if (g.height > 0) o += " height=\"" + g12(g.height) + "\"";
                if (g.source.empty()) o += "/>\n";
                else o += ">\n        <userData code=\"ids:source\" value=\"" + xmlEscape(g.source) + "\"/>\n      </signal>\n";
            }
            o += "    </signals>\n";
        }
        o += "  </road>\n";
    }
    for (auto& c : net.controllers) {
        o += "  <controller id=\"" + xmlEscape(c.id) + "\" name=\"" + xmlEscape(c.name) + "\">\n";
        for (auto& sid : c.signalIds) o += "    <control signalId=\"" + xmlEscape(sid) + "\" type=\"0\"/>\n";
        o += "  </controller>\n";
    }
    o += "</OpenDRIVE>\n";
    (void)fmt;
    return o;
}

void saveXodr(const Network& net, const std::string& path) {
    std::ofstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot write " + path);
    f << toXodr(net);
}

}  // namespace odr
}  // namespace ids
