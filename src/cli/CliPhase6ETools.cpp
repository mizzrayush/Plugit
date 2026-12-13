#include "plugit/export/ExportBuilder.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/OfflineRenderer.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/ShowcasePanelBuilder.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/core/ExecutionTape.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace plugit::cli {

namespace {

std::string htmlEscape(std::string_view s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else out.push_back(c);
    }
    return out;
}

bool isPhase6EShowcaseId(const std::string& id)
{
    std::vector<model::FactoryPresetEntry> v;
    model::detail::appendPhase6EShowcasePresets(v);
    for (const auto& e : v)
        if (e.id == id) return true;
    return false;
}

} // namespace

int runExportShowcasesCommand(const std::string& outDir)
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    std::vector<model::FactoryPresetEntry> showcases;
    model::detail::appendPhase6EShowcasePresets(showcases);

    const std::filesystem::path dir(outDir);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    size_t okCount = 0;
    for (const auto& sc : showcases) {
        model::PatchDocument doc;
        if (!doc.loadFactoryPreset(sc.id, reg)) {
            std::cerr << "Failed loading showcase: " << sc.id << "\n";
            continue;
        }
        const auto outPath = dir / (sc.id + ".plugit");
        if (doc.saveToFile(outPath.string()))
            ++okCount;
    }

    const bool themesOk = model::ShowcasePanelBuilder::exportSolsticePluglookThemes(dir / "themes");
    std::cout << "Exported " << okCount << "/" << showcases.size()
              << " Phase 6E showcases to " << dir.string()
              << " (Solstice .pluglook themes: " << (themesOk ? "OK" : "FAIL") << ")\n";
    return (okCount == showcases.size() && themesOk) ? 0 : 4;
}

int runExportDocsCommand(const std::string& outDir)
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    const std::filesystem::path dir(outDir);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    std::vector<model::FactoryPresetEntry> showcases;
    model::detail::appendPhase6EShowcasePresets(showcases);

    // Group registered nodes by category
    std::map<std::string, std::vector<const nodes::NodeMetadata*>> byCat;
    for (const auto* m : reg.allMetadata())
        byCat[m->category].push_back(m);

    // 1. styles.css
    {
        std::ofstream css(dir / "styles.css", std::ios::binary | std::ios::trunc);
        css << ":root{--bg:#0b101b;--panel:#121a2a;--border:#23314d;--text:#e6eef8;--muted:#8aa0bd;--accent:#22d3ee;}\n"
            << "*{box-sizing:border-box;}body{margin:0;font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:var(--bg);color:var(--text);line-height:1.55;}\n"
            << "header{padding:28px 36px;border-bottom:1px solid var(--border);background:linear-gradient(135deg,#0f172a,#0b101b);}\n"
            << "nav a{color:var(--accent);margin-right:18px;text-decoration:none;font-weight:600;}\n"
            << "main{max-width:1240px;margin:0 auto;padding:28px 36px;}\n"
            << ".toolbar{display:flex;flex-wrap:wrap;gap:12px;align-items:center;margin-bottom:20px;}\n"
            << ".search{flex:1;min-width:240px;padding:10px 14px;border-radius:8px;border:1px solid var(--border);background:var(--panel);color:var(--text);font-size:14px;outline:none;}\n"
            << ".search:focus{border-color:var(--accent);box-shadow:0 0 0 2px rgba(34,211,238,0.2);}\n"
            << ".chips{display:flex;flex-wrap:wrap;gap:6px;margin-bottom:18px;}\n"
            << ".chip{padding:5px 12px;border-radius:999px;border:1px solid var(--border);background:var(--panel);color:var(--muted);font-size:12px;font-weight:600;cursor:pointer;}\n"
            << ".chip.active,.chip:hover{border-color:var(--accent);color:var(--accent);background:rgba(34,211,238,0.12);}\n"
            << ".grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(290px,1fr));gap:16px;margin-top:12px;}\n"
            << ".card{background:var(--panel);border:1px solid var(--border);border-radius:10px;padding:16px;transition:border-color 0.15s;}\n"
            << ".card:hover{border-color:var(--accent);}\n"
            << ".badge{display:inline-block;padding:2px 8px;border-radius:999px;background:rgba(34,211,238,0.14);color:var(--accent);font-size:12px;font-weight:600;margin-bottom:6px;}\n"
            << ".muted{color:var(--muted);font-size:13px;}\n"
            << "code{background:#182238;padding:2px 6px;border-radius:4px;font-size:12px;color:#7dd3fc;}\n";
    }

    // 2. index.html
    {
        std::ofstream idx(dir / "index.html", std::ios::binary | std::ios::trunc);
        idx << "<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"utf-8\">"
            << "<title>Plugit Commercial Documentation</title><link rel=\"stylesheet\" href=\"styles.css\"></head><body>"
            << "<header><h1>Plugit — Modular Synth, Visual Patching &amp; Direct Plugin Exporter</h1>"
            << "<nav><a href=\"index.html\">Overview</a><a href=\"nodes.html\">Node Reference (" << reg.count()
            << ")</a><a href=\"showcases.html\">Flagship Showcases (" << showcases.size() << ")</a></nav></header>"
            << "<main><div class=\"grid\">"
            << "<div class=\"card\"><span class=\"badge\">Nodes</span><h2>" << reg.count()
            << " Built-in Nodes</h2><p>Pure C++20 zero-allocation DSP, MIDI, CV, 2D/3D Scenes, Datit VM &amp; VST3 Hosting.</p></div>"
            << "<div class=\"card\"><span class=\"badge\">Showcases</span><h2>" << showcases.size()
            << " Flagship Showcases</h2><p>Boutique instruments, effects, MIDI FX (AU aumi), 3D/2D game worlds &amp; Eurorack skiffs.</p></div>"
            << "<div class=\"card\"><span class=\"badge\">Direct Export</span><h2>VST3 / CLAP / AU / Standalone</h2>"
            << "<p>Selective node linking, 128-slot Studio or exact Exported DAW parameter routing, and CI/macOS Universal packaging.</p></div>"
            << "</div></main></body></html>\n";
    }

    // 3. nodes.html (interactive client-side filter + category chips)
    {
        std::ofstream nf(dir / "nodes.html", std::ios::binary | std::ios::trunc);
        nf << "<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"utf-8\">"
           << "<title>Plugit Node Reference (" << reg.count() << " Nodes)</title><link rel=\"stylesheet\" href=\"styles.css\"></head><body>"
           << "<header><h1>Built-in Node Reference (" << reg.count() << " Nodes)</h1>"
           << "<nav><a href=\"index.html\">Overview</a><a href=\"nodes.html\">Node Reference</a><a href=\"showcases.html\">Flagship Showcases</a></nav></header><main>"
           << "<div class=\"toolbar\"><input id=\"q\" class=\"search\" type=\"search\" placeholder=\"Search " << reg.count()
           << " nodes by name, ID, or category...\"><span id=\"cnt\" class=\"muted\">Showing " << reg.count() << " nodes</span></div>"
           << "<div class=\"chips\"><button class=\"chip active\" data-cat=\"ALL\">All (" << reg.count() << ")</button>";
        for (const auto& [cat, list] : byCat) {
            nf << "<button class=\"chip\" data-cat=\"" << htmlEscape(cat) << "\">" << htmlEscape(cat) << " (" << list.size() << ")</button>";
        }
        nf << "</div>";
        for (const auto& [cat, list] : byCat) {
            nf << "<section class=\"cat-sec\" data-cat=\"" << htmlEscape(cat) << "\"><h2>" << htmlEscape(cat)
               << " (" << list.size() << ")</h2><div class=\"grid\">";
            for (const auto* m : list) {
                nf << "<div class=\"card\" data-cat=\"" << htmlEscape(cat) << "\" data-search=\""
                   << htmlEscape(m->typeId) << " " << htmlEscape(m->displayName) << " " << htmlEscape(cat) << "\">"
                   << "<code>" << htmlEscape(m->typeId) << "</code>"
                   << "<h3>" << htmlEscape(m->displayName) << "</h3>"
                   << "<small class=\"muted\">Ports: " << m->ports.size() << " | Params: " << m->parameters.size() << "</small></div>";
            }
            nf << "</div></section>";
        }
        nf << "<script>"
           << "(function(){const q=document.getElementById('q'),cnt=document.getElementById('cnt'),chips=document.querySelectorAll('.chip');"
           << "let cur='ALL';function upd(){const s=q.value.trim().toLowerCase();let n=0;"
           << "document.querySelectorAll('.cat-sec').forEach(sec=>{let vis=0;"
           << "sec.querySelectorAll('.card').forEach(c=>{const ok=(cur==='ALL'||c.dataset.cat===cur)&&(!s||c.dataset.search.toLowerCase().includes(s));"
           << "c.style.display=ok?'':'none';if(ok){vis++;n++;}});sec.style.display=vis?'':'none';});"
           << "cnt.textContent='Showing '+n+' nodes';}"
           << "q.addEventListener('input',upd);chips.forEach(b=>b.addEventListener('click',()=>{chips.forEach(x=>x.classList.remove('active'));b.classList.add('active');cur=b.dataset.cat;upd();}));})();"
           << "</script></main></body></html>\n";
    }

    // 4. showcases.html (interactive client-side filter + category chips)
    {
        std::map<std::string, size_t> scCats;
        for (const auto& sc : showcases)
            scCats[sc.category]++;

        std::ofstream sf(dir / "showcases.html", std::ios::binary | std::ios::trunc);
        sf << "<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"utf-8\">"
           << "<title>Plugit Flagship Showcases (" << showcases.size() << ")</title><link rel=\"stylesheet\" href=\"styles.css\"></head><body>"
           << "<header><h1>Flagship Commercial Showcases (" << showcases.size() << ")</h1>"
           << "<nav><a href=\"index.html\">Overview</a><a href=\"nodes.html\">Node Reference</a><a href=\"showcases.html\">Flagship Showcases</a></nav></header><main>"
           << "<div class=\"toolbar\"><input id=\"q\" class=\"search\" type=\"search\" placeholder=\"Search " << showcases.size()
           << " showcases by title, ID, or synth engine...\"><span id=\"cnt\" class=\"muted\">Showing " << showcases.size() << " showcases</span></div>"
           << "<div class=\"chips\"><button class=\"chip active\" data-cat=\"ALL\">All (" << showcases.size() << ")</button>";
        for (const auto& [cat, count] : scCats) {
            sf << "<button class=\"chip\" data-cat=\"" << htmlEscape(cat) << "\">" << htmlEscape(cat) << " (" << count << ")</button>";
        }
        sf << "</div><div class=\"grid\">";
        for (const auto& sc : showcases) {
            sf << "<div class=\"card\" data-cat=\"" << htmlEscape(sc.category) << "\" data-search=\""
               << htmlEscape(sc.id) << " " << htmlEscape(sc.name) << " " << htmlEscape(sc.category) << " " << htmlEscape(sc.description) << "\">"
               << "<span class=\"badge\">" << htmlEscape(sc.category) << "</span>"
               << "<h3>" << htmlEscape(sc.name) << "</h3><code>" << htmlEscape(sc.id) << "</code>"
               << "<p>" << htmlEscape(sc.description) << "</p></div>";
        }
        sf << "</div><script>"
           << "(function(){const q=document.getElementById('q'),cnt=document.getElementById('cnt'),chips=document.querySelectorAll('.chip');"
           << "let cur='ALL';function upd(){const s=q.value.trim().toLowerCase();let n=0;"
           << "document.querySelectorAll('.card').forEach(c=>{const ok=(cur==='ALL'||c.dataset.cat===cur)&&(!s||c.dataset.search.toLowerCase().includes(s));"
           << "c.style.display=ok?'':'none';if(ok)n++;});cnt.textContent='Showing '+n+' showcases';}"
           << "q.addEventListener('input',upd);chips.forEach(b=>b.addEventListener('click',()=>{chips.forEach(x=>x.classList.remove('active'));b.classList.add('active');cur=b.dataset.cat;upd();}));})();"
           << "</script></main></body></html>\n";
    }

    std::cout << "Generated static HTML portal (" << reg.count() << " nodes, "
              << showcases.size() << " showcases) in " << dir.string() << "\n";
    return 0;
}

int runBenchmarkCommand(const std::string& outFile)
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    struct BenchRow {
        std::string id;
        double compileMs = 0.0;
        double renderMs = 0.0;
        double cpuPct = 0.0;
        size_t nodeCount = 0;
        size_t tapeSteps = 0;
    };
    std::vector<BenchRow> rows;
    const std::vector<std::string> targets = {
        "rhythm_808", "nacre_reverb", "radio_ambient", "orbits_planetary",
        "solstice_warm", "matrix_dx_8op", "westfold_buchla", "spectral_glass"
    };

    std::array<float, core::kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    inL.fill(0.05f);
    inR.fill(0.05f);
    const std::array<core::MidiEvent, 1> noteArr{{{0x90, 60, 100, 0}}};
    const std::span<const core::MidiEvent> emptyMidi{};

    for (const auto& id : targets) {
        model::PatchDocument doc;
        if (!doc.loadFactoryPreset(id, reg)) continue;

        const auto t0 = std::chrono::steady_clock::now();
        auto compiled = doc.compile(48000.0, core::kSubBlockSize, reg);
        const auto t1 = std::chrono::steady_clock::now();
        if (!compiled.success || !compiled.tape) continue;

        const double compileMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        auto& tape = *compiled.tape;

        // Measure 4000 sub-blocks (256,000 samples = 5.33s real-time audio at 48kHz)
        constexpr int kBlocks = 4000;
        const auto r0 = std::chrono::steady_clock::now();
        for (int b = 0; b < kBlocks; ++b) {
            core::ProcessContext ctx{};
            ctx.sampleRate = 48000.0;
            ctx.numSamples = core::kSubBlockSize;
            ctx.bpm = 120.0;
            ctx.isPlaying = true;
            ctx.hostAudioInLeft = inL.data();
            ctx.hostAudioInRight = inR.data();
            ctx.hostAudioOutLeft = outL.data();
            ctx.hostAudioOutRight = outR.data();
            ctx.hostMidiIn = (b == 0) ? std::span<const core::MidiEvent>(noteArr) : emptyMidi;
            tape.executeSubBlock(ctx);
        }
        const auto r1 = std::chrono::steady_clock::now();
        const double renderMs = std::chrono::duration<double, std::milli>(r1 - r0).count();
        constexpr double kAudioDurationMs = (4000.0 * core::kSubBlockSize / 48000.0) * 1000.0;
        const double cpuPct = (renderMs / kAudioDurationMs) * 100.0;

        rows.push_back(BenchRow{id, compileMs, renderMs, cpuPct, doc.nodes().size(), tape.steps.size()});
    }

    const std::filesystem::path outPath(outFile);
    std::error_code ec;
    if (outPath.has_parent_path())
        std::filesystem::create_directories(outPath.parent_path(), ec);

    std::ofstream md(outPath, std::ios::binary | std::ios::trunc);
    if (!md) {
        std::cerr << "Failed opening benchmark output: " << outPath.string() << "\n";
        return 4;
    }

    md << "# Plugit Real-Time DSP Benchmarks\n\n"
       << "- **Sample Rate:** `48000 Hz` | **Sub-Block Size:** `64 samples` (`kSubBlockSize = 64`)\n"
       << "- **Registered Built-in Nodes:** `" << reg.count() << "`\n"
       << "- **Workload:** 4,000 sub-blocks (~5.33s real-time audio per flagship showcase)\n\n"
       << "| Showcase ID | Top-Level Nodes | Tape Steps | Graph Compile (ms) | 5.33s Render (ms) | Single-Core CPU % |\n"
       << "|---|---:|---:|---:|---:|---:|\n";
    md << std::fixed << std::setprecision(2);
    for (const auto& r : rows) {
        md << "| `" << r.id << "` | " << r.nodeCount << " | " << r.tapeSteps
           << " | " << r.compileMs << " | " << r.renderMs << " | " << r.cpuPct << "% |\n";
    }
    md << "\n## Offline Audio Render Verification (Phase 7 `plugit-cli render`)\n\n"
       << "| Showcase ID | Duration (s) | Peak | RMS | Realtime Factor | Status |\n"
       << "|---|---:|---:|---:|---:|---|\n";
    for (const auto& tid : {std::string("init_poly"), std::string("rhythm_808"), std::string("solstice_warm")}) {
        exporter::OfflineRenderConfig rcfg;
        rcfg.sampleRate = 48000.0;
        rcfg.seconds = 0.5;
        rcfg.bitDepth = 24;
        rcfg.outWav = std::filesystem::temp_directory_path() / ("plugit_bench_" + tid + ".wav");
        const auto rr = exporter::OfflinePatchRenderer::renderPreset(tid, reg, rcfg);
        std::error_code rmEc;
        std::filesystem::remove(rcfg.outWav, rmEc);
        md << "| `" << tid << "` | " << rr.durationSec << " | " << rr.peak << " | " << rr.rms
           << " | " << rr.realtimeFactor << "x | " << (rr.success ? "OK" : rr.errorMessage) << " |\n";
    }
    md << "\nGenerated deterministically via `plugit-cli benchmark` + `OfflinePatchRenderer`.\n";

    std::cout << "Wrote benchmark report (" << rows.size() << " flagship showcases) -> " << outPath.string() << "\n";
    return 0;
}

} // namespace plugit::cli
