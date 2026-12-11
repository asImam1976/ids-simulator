// IDS Engine - internal: flowing PDF layout (headings, wrapped text, tables, simple charts) on top of
// PdfWriter. Shared by the trainee record (records.cpp) and the course reports (analytics.cpp).
#pragma once
#include <sstream>
#include <string>
#include <vector>
#include "ids/records.h"

namespace ids {

inline const char* const kDisclaimer =
    "Simulator assessment record. Final qualification requires actual-vehicle assessment under applicable Nigerian Army rules.";

// Flowing layout on top of PdfWriter: tracks the cursor and breaks pages.
struct PdfDoc {
    PdfWriter w;
    double y = 0, margin = 40;
    int page = 0;
    std::string footer;
    void start() { w.newPage(); ++page; y = margin; foot(); }
    void foot() {
        w.line(margin, PdfWriter::kHeight - 34, PdfWriter::kWidth - margin, PdfWriter::kHeight - 34, 0.4, 0.6);
        w.text(margin, PdfWriter::kHeight - 22, 7.5, footer, false, 0.4, 0.4, 0.4);
        w.text(PdfWriter::kWidth - margin - 40, PdfWriter::kHeight - 22, 7.5, "Page " + std::to_string(page), false, 0.4, 0.4, 0.4);
    }
    void need(double h) { if (y + h > PdfWriter::kHeight - 50) start(); }
    void heading(const std::string& s) {
        need(34); y += 10;
        w.text(margin, y + 11, 12, s, true, 0.12, 0.16, 0.35);
        y += 15; w.line(margin, y, PdfWriter::kWidth - margin, y, 1.2, 0.25); y += 8;
    }
    void para(const std::string& s, double size = 9.5, bool bold = false, double r = 0, double g = 0, double b = 0) {
        // simple word wrap
        double maxW = PdfWriter::kWidth - 2 * margin;
        std::istringstream is(s); std::string word, lineS;
        auto flush = [&]() { need(size + 4); w.text(margin, y + size, size, lineS, bold, r, g, b); y += size + 4; lineS.clear(); };
        while (is >> word) {
            std::string cand = lineS.empty() ? word : lineS + " " + word;
            if (PdfWriter::textWidth(cand, size, bold) > maxW && !lineS.empty()) { flush(); lineS = word; }
            else lineS = cand;
        }
        if (!lineS.empty()) flush();
    }
    // Table: columns as fractions of the width; cells are clipped to fit.
    void table(const std::vector<double>& cols, const std::vector<std::string>& head, const std::vector<std::vector<std::string>>& rows,
               int colourCol = -1) {
        double W = PdfWriter::kWidth - 2 * margin, rh = 14, size = 8;
        auto drawRow = [&](const std::vector<std::string>& cells, bool isHead) {
            need(rh);
            if (isHead) w.box(margin, y, W, rh, 0.89, 0.91, 0.95);
            double x = margin;
            for (std::size_t i = 0; i < cols.size() && i < cells.size(); ++i) {
                double cw = cols[i] * W;
                std::string c = cells[i];
                while (!c.empty() && PdfWriter::textWidth(c, size, isHead) > cw - 6) c.pop_back();
                if (c.size() < cells[i].size() && c.size() > 2) c = c.substr(0, c.size() - 2) + "..";
                double r = 0, g = 0, b = 0;
                if (!isHead && static_cast<int>(i) == colourCol) {
                    bool good = cells[i].rfind("PASS", 0) == 0 || cells[i] == "verified" || cells[i] == "OK";
                    if (good) { g = 0.42; b = 0.18; } else { r = 0.65; }
                }
                w.text(x + 3, y + rh - 4, size, c, isHead || static_cast<int>(i) == colourCol, r, g, b);
                x += cw;
            }
            w.line(margin, y + rh, margin + W, y + rh, 0.3, 0.7);
            y += rh;
        };
        drawRow(head, true);
        for (auto& r : rows) drawRow(r, false);
        y += 4;
    }
};

}  // namespace ids
