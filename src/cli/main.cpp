#include "plugit/core/datit/DatitCppTranspiler.h"
#include "plugit/core/dsp/PathSandbox.h"
#include "plugit/export/ExportBuilder.h"
#include "plugit/export/OfflineRenderer.h"

namespace plugit::cli {
int runExportShowcasesCommand(const std::string& outDir);
int runExportDocsCommand(const std::string& outDir);
int runBenchmarkCommand(const std::string& outFile);
}
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/GraphDoctor6B.h"
#include "plugit/model/McpbArchiveWriter.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/model/PatchDiffEngine6B.h"
#include "plugit/nodes/CoreNodes.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace plugit;

std::vector<exporter::ExportFormat> parseFormats(
    const std::string& csv,
    exporter::ExportTargetPlatform platform)
{
    std::vector<std::string> tokens;
    std::stringstream ss(csv);
    std::string tok;
    while (std::getline(ss, tok, ','))
        tokens.push_back(tok);
    auto selection = exporter::parseFormatTokens(tokens, platform);
    for (const auto& dropped : selection.dropped)
        std::cerr << "format not supported for target '" << exporter::targetPlatformName(platform) << "', ignored: " << dropped << "\n";
    return selection.formats;
}

void printUsage()
{
    std::cout << "plugit-cli — Direct Standalone / VST3 / CLAP Exporter\n"
              << "Usage:\n"
              << "  plugit-cli list-presets\n"
              << "  plugit-cli validate (--preset <id> | --patch <file.plugit>)\n"
              << "  plugit-cli transpile --in <file.datit> --out <file.h> --class <ClassName> [--ns <Namespace>] [--type-id <TypeId>]\n"
              << "  plugit-cli pack-mod --patch <file.plugit> --out <file.plugmodpack> [--name <PackName>] [--author <Author>]\n"
              << "  plugit-cli export-factory-pack --out <dir>\n"
              << "  plugit-cli doctor (<patch.plugit> | --preset <id>)\n"
              << "  plugit-cli diff (--preset-a <id> --preset-b <id> | <a.plugit> <b.plugit>)\n"
              << "  plugit-cli gen-help-patches [--out <dir>]\n"
              << "  plugit-cli build-mcpb --out <file.mcpb>\n"
              << "  plugit-cli check-sdk [--patch <file.plugit>] [--source <file.cpp>]... [--type-id <id>] [--sdk <dir>]\n"
              << "  plugit-cli render (--preset <id> | --patch <file.plugit> | --batch-showcases) --out <path>\n"
              << "             [--seconds N] [--tail N] [--sr HZ] [--bits 16|24|32] [--bpm BPM] [--midi <file.mid>] [--seed N]\n"
              << "  plugit-cli export (--preset <id> | --patch <file.plugit>) --out <dir>\n"
              << "             [--target windows|linux|macos-source] [--wsl-distro <name>]\n"
              << "             [--formats Standalone,VST3,CLAP[,LV2|AU,AUv3]] [--name MyPlugin] [--company MyCo]\n"
              << "             [--sdk <dir>] [--deps <dir>] [--build-type RelWithDebInfo|Release] [--codegen-only]\n"
              << "             [--installer] [--build-installer] [--eula <file.txt>] [--icon <icon.ico>] [--publisher-url <url>]\n"
              << "             [--sign-thumbprint <sha1> | --sign-pfx <cert.pfx>] [--sign-timestamp-url <url>]\n";
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        printUsage();
        return 1;
    }

    const std::string cmd = argv[1];
    if (cmd == "list-presets") {
        for (const auto& p : model::PatchDocument::factoryPresets())
            std::cout << p.id << " | " << p.name << " [" << p.category << "] - " << p.description << "\n";
        return 0;
    }

    if (cmd == "check-sdk") {
        std::vector<std::string> sourcePaths;
        std::string patchPath;
        std::string typeId;
        std::string sdkDir;
        for (int i = 2; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--source" && i + 1 < argc) sourcePaths.push_back(argv[++i]);
            else if (arg == "--patch" && i + 1 < argc) patchPath = argv[++i];
            else if (arg == "--type-id" && i + 1 < argc) typeId = argv[++i];
            else if (arg == "--sdk" && i + 1 < argc) sdkDir = argv[++i];
        }
        const std::filesystem::path sdkRoot = sdkDir.empty()
            ? exporter::ExportBuilder::detectSdkRoot()
            : std::filesystem::path(sdkDir);

        std::vector<model::CustomCppNodeSpec> specs;
        if (!patchPath.empty()) {
            nodes::NodeRegistry reg;
            nodes::registerAllBuiltinNodes(reg);
            model::PatchDocument doc;
            std::string err;
            if (!doc.loadFromFile(patchPath, reg, &err)) {
                std::cerr << "Failed to load patch '" << patchPath << "': " << err << "\n";
                return 2;
            }
            for (const auto& cs : doc.customCppNodes())
                specs.push_back(cs);
        }
        for (const auto& sp : sourcePaths) {
            model::CustomCppNodeSpec s;
            s.typeId = (sourcePaths.size() == 1) ? typeId : std::string{};
            s.sourcePath = sp;
            s.abiVersion = 1;
            specs.push_back(std::move(s));
        }
        if (specs.empty()) {
            std::cerr << "check-sdk: pass --source <file.cpp> or --patch <file.plugit> with customCppNodes.\n";
            return 1;
        }
        bool allOk = true;
        for (const auto& sp : specs) {
            const auto res = exporter::ExportValidator::validateCustomNodeSource(sp, sdkRoot);
            if (!res.valid)
                allOk = false;
            std::cout << (res.valid ? "[OK] " : "[ERR] ")
                      << (res.detectedTypeId.empty() ? sp.sourcePath : res.detectedTypeId)
                      << " (" << sp.sourcePath << ")\n";
            for (const auto& iss : res.issues) {
                std::cout << "  [" << (iss.severity == exporter::ExportValidationIssue::Severity::Error ? "ERR" : "WARN")
                          << "] " << iss.code << ": " << iss.message << "\n";
            }
        }
        return allOk ? 0 : 3;
    }

    if (cmd == "build-mcpb") {
        std::string outMcpb = "tools/plugit_mcp/plugit-docs.mcpb";
        for (int i = 2; i < argc; ++i) {
            if (std::string(argv[i]) == "--out" && i + 1 < argc)
                outMcpb = argv[++i];
        }
        nodes::NodeRegistry reg;
        nodes::registerAllBuiltinNodes(reg);
        std::string err;
        if (!model::McpbArchiveWriter::buildPlugitDocsMcpb(outMcpb, reg, "plugit-mcp", &err)) {
            std::cerr << err << "\n";
            return 2;
        }
        std::cout << "Built .mcpb bundle: " << outMcpb << "\n";
        return 0;
    }

    if (cmd == "gen-help-patches") {
        std::string outDir = "assets/help";
        for (int i = 2; i < argc; ++i) {
            if (std::string(argv[i]) == "--out" && i + 1 < argc)
                outDir = argv[++i];
        }
        std::error_code ec;
        std::filesystem::create_directories(outDir, ec);
        nodes::NodeRegistry reg;
        nodes::registerAllBuiltinNodes(reg);
        int written = 0;
        for (const auto* meta : reg.allMetadata()) {
            if (!meta) continue;
            model::PatchDocument doc;
            doc.setName("Help: " + meta->displayName);
            const uint64_t outId = doc.addNode(reg, "core.audio_out", 760.0f, 180.0f, false);
            const uint64_t tgtId = doc.addNode(reg, meta->typeId, 420.0f, 180.0f, false);
            bool hasAudIn = false, hasAudOut = false, hasCvOut = false, hasMidiIn = false, hasMidiOut = false;
            uint32_t firstAudIn = 0, firstAudOut = 0, firstCvOut = 0, firstMidiIn = 0, firstMidiOut = 0;
            uint32_t inIdx = 0, outIdx = 0;
            for (const auto& p : meta->ports) {
                if (!p.isOutput) {
                    if (p.type == core::SignalType::Audio && !hasAudIn) { hasAudIn = true; firstAudIn = inIdx; }
                    if (p.type == core::SignalType::Midi && !hasMidiIn) { hasMidiIn = true; firstMidiIn = inIdx; }
                    ++inIdx;
                } else {
                    if (p.type == core::SignalType::Audio && !hasAudOut) { hasAudOut = true; firstAudOut = outIdx; }
                    if (p.type == core::SignalType::CV && !hasCvOut) { hasCvOut = true; firstCvOut = outIdx; }
                    if (p.type == core::SignalType::Midi && !hasMidiOut) { hasMidiOut = true; firstMidiOut = outIdx; }
                    ++outIdx;
                }
            }
            if (hasMidiIn) {
                const uint64_t mId = doc.addNode(reg, "core.midi_in", 80.0f, 120.0f, false);
                doc.addCable(core::SignalType::Midi, mId, 0, tgtId, firstMidiIn, false);
            }
            if (hasAudIn && hasAudOut) {
                const uint64_t oscId = doc.addNode(reg, "osc.basic", 120.0f, 220.0f, false);
                doc.addCable(core::SignalType::Audio, oscId, 0, tgtId, firstAudIn, false);
                doc.addCable(core::SignalType::Audio, tgtId, firstAudOut, outId, 0, false);
                doc.addCable(core::SignalType::Audio, tgtId, firstAudOut, outId, 1, false);
            } else if (hasAudOut) {
                doc.addCable(core::SignalType::Audio, tgtId, firstAudOut, outId, 0, false);
                doc.addCable(core::SignalType::Audio, tgtId, firstAudOut, outId, 1, false);
            } else if (hasCvOut) {
                const uint64_t oscId = doc.addNode(reg, "osc.basic", 220.0f, 300.0f, false);
                const uint64_t svfId = doc.addNode(reg, "flt.svf", 560.0f, 240.0f, false);
                doc.addCable(core::SignalType::Audio, oscId, 0, svfId, 0, false);
                doc.addCable(core::SignalType::CV, tgtId, firstCvOut, svfId, 1, false);
                doc.addCable(core::SignalType::Audio, svfId, 0, outId, 0, false);
                doc.addCable(core::SignalType::Audio, svfId, 0, outId, 1, false);
            } else if (hasMidiOut) {
                const uint64_t cvId = doc.addNode(reg, "midi.note_to_cv", 520.0f, 220.0f, false);
                const uint64_t oscId = doc.addNode(reg, "osc.basic", 640.0f, 180.0f, false);
                doc.addCable(core::SignalType::Midi, tgtId, firstMidiOut, cvId, 0, false);
                doc.addCable(core::SignalType::CV, cvId, 0, oscId, 0, false);
                doc.addCable(core::SignalType::Audio, oscId, 0, outId, 0, false);
                doc.addCable(core::SignalType::Audio, oscId, 0, outId, 1, false);
            } else {
                const uint64_t oscId = doc.addNode(reg, "osc.basic", 120.0f, 320.0f, false);
                doc.addCable(core::SignalType::Audio, oscId, 0, outId, 0, false);
                doc.addCable(core::SignalType::Audio, oscId, 0, outId, 1, false);
            }
            model::GraphGroupFrame frame;
            frame.title = "Help: " + meta->displayName + " (" + meta->typeId + ")";
            frame.x = 40.0f; frame.y = 60.0f; frame.w = 820.0f; frame.h = 340.0f;
            doc.addGroupFrame(std::move(frame), false);
            const auto outFile = std::filesystem::path(outDir) / (meta->typeId + ".plugit");
            if (doc.saveToFile(outFile.string()))
                ++written;
        }
        std::cout << "Generated " << written << " playable .plugit help patches in " << outDir << "\n";
        return written > 0 ? 0 : 6;
    }

    if (cmd == "pack-mod") {
        std::string patchPath;
        std::string outPath = "./modules.plugmodpack";
        std::string packName = "Custom Pack";
        std::string author = "Plugit User";
        for (int i = 2; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--patch" && i + 1 < argc) patchPath = argv[++i];
            else if (arg == "--out" && i + 1 < argc) outPath = argv[++i];
            else if (arg == "--name" && i + 1 < argc) packName = argv[++i];
            else if (arg == "--author" && i + 1 < argc) author = argv[++i];
        }
        if (patchPath.empty()) { std::cerr << "pack-mod requires --patch\n"; return 1; }
        nodes::NodeRegistry reg;
        nodes::registerAllBuiltinNodes(reg);
        model::PatchDocument doc;
        std::string err;
        if (!doc.loadFromFile(patchPath, reg, &err)) { std::cerr << err << "\n"; return 2; }
        model::ModulePackBundle bundle;
        bundle.packMeta.name = packName;
        bundle.packMeta.author = author;
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "core.audio_out" || n.typeId == "core.midi_in" || n.typeId == "core.audio_in") continue;
            model::ModuleArchiveMetadata m = bundle.packMeta;
            m.name = n.label.empty() ? n.typeId : n.label;
            bundle.modules.push_back(model::ModulePackager::captureNodeAsModule(n, doc, std::move(m)));
        }
        if (!model::ModulePackager::saveModulePack(bundle, std::filesystem::path(outPath), &err)) {
            std::cerr << err << "\n"; return 4;
        }
        std::cout << "Packed " << bundle.modules.size() << " module(s) -> " << outPath << "\n";
        return 0;
    }

    if (cmd == "export-factory-pack") {
        std::string outDir = "./FactoryModules6B";
        for (int i = 2; i < argc; ++i) {
            if (std::string(argv[i]) == "--out" && i + 1 < argc) outDir = argv[++i];
        }
        nodes::NodeRegistry reg;
        nodes::registerAllBuiltinNodes(reg);
        std::string err;
        if (!model::FactoryModuleLibrary6B::exportFactoryLibraryToDirectory(std::filesystem::path(outDir), reg, &err)) {
            std::cerr << "export-factory-pack failed: " << err << "\n";
            return 4;
        }
        std::cout << "Exported " << model::FactoryModuleLibrary6B::allSpecs().size()
                  << " factory modules across " << model::FactoryModuleLibrary6B::allPacks().size()
                  << " packs + presets to " << outDir << "\n";
        return 0;
    }

    if (cmd == "doctor") {
        std::string presetId;
        std::string patchPath;
        bool autoFix = false;
        for (int i = 2; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--preset" && i + 1 < argc) presetId = argv[++i];
            else if (a == "--patch" && i + 1 < argc) patchPath = argv[++i];
            else if (a == "--fix") autoFix = true;
            else if (patchPath.empty() && a.rfind("--", 0) != 0) patchPath = a;
        }
        nodes::NodeRegistry reg;
        nodes::registerAllBuiltinNodes(reg);
        model::PatchDocument doc;
        if (!presetId.empty()) {
            if (!doc.loadFactoryPreset(presetId, reg)) {
                std::cerr << "Unknown preset: " << presetId << "\n";
                return 2;
            }
        } else if (!patchPath.empty()) {
            std::string err;
            if (!doc.loadFromFile(patchPath, reg, &err)) {
                std::cerr << "Failed to load patch: " << err << "\n";
                return 2;
            }
        } else {
            printUsage();
            return 1;
        }
        if (autoFix) {
            const auto fx = model::GraphDoctor6B::applyAutoFixes(doc, reg, false);
            if (fx.modified && !patchPath.empty())
                doc.saveToFile(patchPath);
        }
        const auto rep = model::GraphDoctor6B::analyze(doc, reg);
        std::cout << rep.formatTextReport();
        return rep.errorCount == 0 ? 0 : 3;
    }

    if (cmd == "export-showcases") {
        std::string outDir = "./assets/showcase";
        for (int i = 2; i < argc; ++i)
            if (std::string(argv[i]) == "--out" && i + 1 < argc) outDir = argv[++i];
        return plugit::cli::runExportShowcasesCommand(outDir);
    }

    if (cmd == "export-docs") {
        std::string outDir = "./docs/site";
        for (int i = 2; i < argc; ++i)
            if (std::string(argv[i]) == "--out" && i + 1 < argc) outDir = argv[++i];
        return plugit::cli::runExportDocsCommand(outDir);
    }

    if (cmd == "benchmark") {
        std::string outFile = "./docs/BENCHMARKS.md";
        for (int i = 2; i < argc; ++i)
            if (std::string(argv[i]) == "--out" && i + 1 < argc) outFile = argv[++i];
        return plugit::cli::runBenchmarkCommand(outFile);
    }

    if (cmd == "diff") {
        std::string preA, preB, fileA, fileB;
        bool jsonMode = false;
        for (int i = 2; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--preset-a" && i + 1 < argc) preA = argv[++i];
            else if (a == "--preset-b" && i + 1 < argc) preB = argv[++i];
            else if (a == "--json") jsonMode = true;
            else if (fileA.empty()) fileA = a;
            else if (fileB.empty()) fileB = a;
        }
        nodes::NodeRegistry reg;
        nodes::registerAllBuiltinNodes(reg);
        model::PatchDocument docA, docB;
        if (!preA.empty() && !preB.empty()) {
            if (!docA.loadFactoryPreset(preA, reg) || !docB.loadFactoryPreset(preB, reg)) {
                std::cerr << "Unknown factory preset in diff command\n";
                return 2;
            }
        } else if (!fileA.empty() && !fileB.empty()) {
            std::string err;
            if (!docA.loadFromFile(fileA, reg, &err) || !docB.loadFromFile(fileB, reg, &err)) {
                std::cerr << "Failed to load diff patch: " << err << "\n";
                return 2;
            }
        } else {
            printUsage();
            return 1;
        }
        const auto d = model::PatchDiffEngine6B::diff(docA, docB);
        std::cout << (jsonMode ? d.toJson().dump(2) : d.formatSummary());
        return 0;
    }

    if (cmd == "transpile") {
        std::string inPath;
        std::string outPath;
        std::string className = "DatitTranspiledNode";
        std::string nsName = "plugit::generated";
        std::string typeId;
        for (int i = 2; i < argc; ++i) {
            const std::string arg = argv[i];
            auto nextVal = [&](std::string& dst) -> bool {
                if (i + 1 >= argc) return false;
                dst = argv[++i];
                return true;
            };
            if (arg == "--in") nextVal(inPath);
            else if (arg == "--out") nextVal(outPath);
            else if (arg == "--class") nextVal(className);
            else if (arg == "--ns") nextVal(nsName);
            else if (arg == "--type-id") nextVal(typeId);
        }
        if (inPath.empty() || outPath.empty()) {
            std::cerr << "transpile requires --in <file.datit> and --out <file.h>\n";
            return 1;
        }
        std::ifstream ifs(inPath, std::ios::binary);
        if (!ifs) {
            std::cerr << "Failed to open Datit source: " << inPath << "\n";
            return 2;
        }
        std::ostringstream ss;
        ss << ifs.rdbuf();
        const std::string src = ss.str();
        if (typeId.empty())
            typeId = "datit.tx." + className;

        core::datit::TranspileOptions opts;
        opts.className = className;
        opts.namespaceName = nsName;
        opts.typeId = typeId;
        opts.emitHeaderIncludes = true;
        const auto tx = core::datit::DatitCppTranspiler::transpileSource(src, opts);
        if (!tx.success) {
            std::cerr << "Transpile error:\n" << tx.diagnostics.format(src) << "\n";
            return 3;
        }
        std::error_code ec;
        const auto outFs = std::filesystem::path(outPath);
        if (outFs.has_parent_path())
            std::filesystem::create_directories(outFs.parent_path(), ec);
        std::ofstream ofs(outFs, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            std::cerr << "Failed to open output header: " << outPath << "\n";
            return 4;
        }
        ofs << "#pragma once\n" << tx.cppCode;
        if (!ofs.good()) {
            std::cerr << "Failed writing output header: " << outPath << "\n";
            return 4;
        }
        std::cout << "Transpiled " << inPath << " -> " << outPath << " (" << className << ")\n";
        return 0;
    }

    if (cmd == "render") {
        exporter::OfflineRenderConfig rcfg;
        std::string rPreset, rPatch, rOut, rMidi;
        bool batchShowcases = false;
        size_t maxBatch = 0;

        auto parseDoubleStrict = [](const std::string& s, double& out) -> bool {
            try {
                size_t idx = 0;
                const double v = std::stod(s, &idx);
                if (idx != s.size() || !std::isfinite(v)) return false;
                out = v;
                return true;
            } catch (...) {
                return false;
            }
        };
        auto parseUint64Strict = [](const std::string& s, uint64_t& out) -> bool {
            if (s.empty() || s.front() == '-') return false;
            try {
                size_t idx = 0;
                const uint64_t v = std::stoull(s, &idx);
                if (idx != s.size()) return false;
                out = v;
                return true;
            } catch (...) {
                return false;
            }
        };

        for (int i = 2; i < argc; ++i) {
            const std::string arg = argv[i];
            auto nextVal = [&](std::string& dst) -> bool {
                if (i + 1 >= argc) return false;
                dst = argv[++i];
                return true;
            };
            std::string val;
            if (arg == "--help" || arg == "-h") { printUsage(); return 0; }
            else if (arg == "--preset") { if (!nextVal(rPreset)) return 1; }
            else if (arg == "--patch") { if (!nextVal(rPatch)) return 1; }
            else if (arg == "--out") { if (!nextVal(rOut)) return 1; }
            else if (arg == "--midi") { if (!nextVal(rMidi)) return 1; }
            else if (arg == "--seconds") {
                double d = 0.0;
                if (!nextVal(val) || !parseDoubleStrict(val, d) || d <= 0.0 || d > 3600.0) {
                    std::cerr << "Invalid --seconds value: " << val << "\n";
                    return 1;
                }
                rcfg.seconds = d;
            } else if (arg == "--tail") {
                double d = 0.0;
                if (!nextVal(val) || !parseDoubleStrict(val, d) || d < 0.0 || d > 600.0) {
                    std::cerr << "Invalid --tail value: " << val << "\n";
                    return 1;
                }
                rcfg.tailSeconds = d;
            } else if (arg == "--sr") {
                double d = 0.0;
                if (!nextVal(val) || !parseDoubleStrict(val, d) || d < 8000.0 || d > 384000.0) {
                    std::cerr << "Invalid --sr value (expected 8000..384000): " << val << "\n";
                    return 1;
                }
                rcfg.sampleRate = d;
            } else if (arg == "--bpm") {
                double d = 0.0;
                if (!nextVal(val) || !parseDoubleStrict(val, d) || d < 20.0 || d > 400.0) {
                    std::cerr << "Invalid --bpm value (expected 20..400): " << val << "\n";
                    return 1;
                }
                rcfg.bpm = d;
            } else if (arg == "--bits") {
                uint64_t b = 0;
                if (!nextVal(val) || !parseUint64Strict(val, b) || (b != 16 && b != 24 && b != 32)) {
                    std::cerr << "Invalid --bits value (expected 16, 24, or 32): " << val << "\n";
                    return 1;
                }
                rcfg.bitDepth = static_cast<int>(b);
            } else if (arg == "--seed") {
                uint64_t u = 0;
                if (!nextVal(val) || !parseUint64Strict(val, u)) {
                    std::cerr << "Invalid --seed value: " << val << "\n";
                    return 1;
                }
                rcfg.seed = static_cast<uint32_t>(u);
            } else if (arg == "--batch-showcases") {
                batchShowcases = true;
            } else if (arg == "--limit") {
                uint64_t lim = 0;
                if (!nextVal(val) || !parseUint64Strict(val, lim)) {
                    std::cerr << "Invalid --limit value: " << val << "\n";
                    return 1;
                }
                maxBatch = static_cast<size_t>(lim);
            } else {
                std::cerr << "Unknown render flag: " << arg << "\n";
                return 1;
            }
        }

        if (rOut.empty()) {
            std::cerr << "render requires --out <file.wav | dir>\n";
            return 1;
        }
        if (!batchShowcases && rPreset.empty() && rPatch.empty()) {
            std::cerr << "render requires --preset <id>, --patch <file.plugit>, or --batch-showcases\n";
            return 1;
        }

        nodes::NodeRegistry reg;
        nodes::registerAllBuiltinNodes(reg);

        if (batchShowcases) {
            const auto batch = exporter::OfflinePatchRenderer::renderShowcaseDemos(
                core::dsp::utf8ToPath(rOut), reg, maxBatch, rcfg.seconds, rcfg.sampleRate, rcfg.bitDepth);
            size_t ok = 0;
            for (const auto& item : batch) {
                if (item.render.success) {
                    ++ok;
                    std::cout << item.id << ": " << item.render.summaryLine << "\n";
                } else {
                    std::cerr << item.id << " FAIL: " << item.render.errorMessage << "\n";
                }
            }
            return (ok == batch.size() && !batch.empty()) ? 0 : 4;
        }

        rcfg.outWav = core::dsp::utf8ToPath(rOut);
        if (!rMidi.empty()) rcfg.midiFile = core::dsp::utf8ToPath(rMidi);
        const auto rr = !rPreset.empty()
            ? exporter::OfflinePatchRenderer::renderPreset(rPreset, reg, rcfg)
            : exporter::OfflinePatchRenderer::renderPatchFile(core::dsp::utf8ToPath(rPatch), reg, rcfg);
        if (!rr.success) {
            std::cerr << "Render failed: " << rr.errorMessage << "\n";
            return 4;
        }
        std::cout << rr.summaryLine << "\n";
        return 0;
    }

    std::string presetId;
    std::string patchPath;
    std::string outDir = "./exported";
    std::string formatsCsv = "Standalone,VST3,CLAP";
    std::string targetRaw;
    std::string wslDistro;
    std::string pluginName;
    std::string companyName;
    std::string sdkDir;
    std::string depsDir;
    std::string buildType = "RelWithDebInfo";
    bool codegenOnly = false;
    bool cliInstaller = false;
    bool cliBuildInstaller = false;
    std::string signThumbprint;
    std::string signPfx;
    std::string signTimestampUrl;
    std::string eulaPath;
    std::string iconPath;
    std::string publisherUrl;

    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        auto nextVal = [&](std::string& dst) -> bool {
            if (i + 1 >= argc) return false;
            dst = argv[++i];
            return true;
        };
        if (arg == "--help" || arg == "-h") {
            printUsage();
            return 0;
        }
        else if (arg == "--preset") nextVal(presetId);
        else if (arg == "--patch") nextVal(patchPath);
        else if (arg == "--out") nextVal(outDir);
        else if (arg == "--target") nextVal(targetRaw);
        else if (arg == "--wsl-distro") nextVal(wslDistro);
        else if (arg == "--formats") nextVal(formatsCsv);
        else if (arg == "--name") nextVal(pluginName);
        else if (arg == "--company") nextVal(companyName);
        else if (arg == "--sdk") nextVal(sdkDir);
        else if (arg == "--deps") nextVal(depsDir);
        else if (arg == "--build-type") nextVal(buildType);
        else if (arg == "--codegen-only") codegenOnly = true;
        else if (arg == "--installer") cliInstaller = true;
        else if (arg == "--build-installer") { cliInstaller = true; cliBuildInstaller = true; }
        else if (arg == "--sign-thumbprint") nextVal(signThumbprint);
        else if (arg == "--sign-pfx") nextVal(signPfx);
        else if (arg == "--sign-timestamp-url") nextVal(signTimestampUrl);
        else if (arg == "--eula") nextVal(eulaPath);
        else if (arg == "--icon") nextVal(iconPath);
        else if (arg == "--publisher-url") nextVal(publisherUrl);
    }

    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    model::PatchDocument doc;

    if (!presetId.empty()) {
        if (!doc.loadFactoryPreset(presetId, reg)) {
            std::cerr << "Unknown factory preset: " << presetId << "\n";
            return 2;
        }
    } else if (!patchPath.empty()) {
        std::string err;
        if (!doc.loadFromFile(patchPath, reg, &err)) {
            std::cerr << "Failed to load patch: " << err << "\n";
            return 2;
        }
    } else {
        printUsage();
        return 1;
    }

    exporter::ExportRequest req;
    req.outputDir = outDir;
    req.sdkRootDir = sdkDir;
    req.depsCacheDir = depsDir;
    req.targetPlatform = targetRaw.empty()
        ? exporter::parseTargetPlatform(doc.exportConfig().targetPlatform)
        : exporter::parseTargetPlatform(targetRaw);
    req.wslDistro = wslDistro;
    req.formats = parseFormats(formatsCsv, req.targetPlatform);
    req.buildType = buildType;
    if (const char* pfxEnv = std::getenv("PLUGIT_SIGN_PFX_PASSWORD"))
        req.signingPfxPassword = pfxEnv;

    const bool hasPackagingFlags = cliInstaller || cliBuildInstaller
        || !signThumbprint.empty() || !signPfx.empty() || !signTimestampUrl.empty()
        || !eulaPath.empty() || !iconPath.empty() || !publisherUrl.empty();

    if (!pluginName.empty() || !companyName.empty() || hasPackagingFlags) {
        auto cfg = doc.exportConfig();
        if (!pluginName.empty()) cfg.pluginName = pluginName;
        if (!companyName.empty()) cfg.companyName = companyName;
        if (cliInstaller) cfg.installerConfig.generateIss = true;
        if (cliBuildInstaller) {
            cfg.installerConfig.generateIss = true;
            cfg.installerConfig.buildSetupExe = true;
        }
        if (!eulaPath.empty()) cfg.installerConfig.eulaPath = eulaPath;
        if (!iconPath.empty()) cfg.installerConfig.iconPath = iconPath;
        if (!publisherUrl.empty()) cfg.installerConfig.publisherUrl = publisherUrl;
        if (!signThumbprint.empty()) {
            cfg.signingConfig.enabled = true;
            cfg.signingConfig.certThumbprint = signThumbprint;
        }
        if (!signPfx.empty()) {
            cfg.signingConfig.enabled = true;
            cfg.signingConfig.pfxPath = signPfx;
        }
        if (!signTimestampUrl.empty())
            cfg.signingConfig.timestampUrl = signTimestampUrl;
        req.overrideConfig = cfg;
    }

    if (cmd == "validate") {
        const auto rep = exporter::ExportValidator::validate(doc, req);
        std::cout << "Valid: " << (rep.valid ? "YES" : "NO")
                  << " | Used Nodes: " << rep.usedNodeTypeIds.size()
                  << " | Exposed Params: " << rep.exposedParameters.size() << "\n";
        for (const auto& iss : rep.issues)
            std::cout << "  [" << (iss.severity == exporter::ExportValidationIssue::Severity::Error ? "ERR" : "WARN")
                      << "] " << iss.code << ": " << iss.message << "\n";
        return rep.valid ? 0 : 3;
    }

    if (cmd == "export") {
        if (codegenOnly) {
            if (req.sdkRootDir.empty()) req.sdkRootDir = exporter::ExportBuilder::detectSdkRoot();
            if (req.depsCacheDir.empty()) req.depsCacheDir = exporter::ExportBuilder::detectDepsCache(req.sdkRootDir);
            const auto rep = exporter::ExportValidator::validate(doc, req);
            if (!rep.valid) {
                for (const auto& iss : rep.issues) std::cerr << iss.code << ": " << iss.message << "\n";
                return 3;
            }
            const auto gen = exporter::ManifestCodegen::generate(doc, rep, req);
            if (!gen.success) {
                std::cerr << gen.errorMessage << "\n";
                return 4;
            }
            std::cout << "Generated project at: " << gen.stagingDir.string() << "\n";
            if (!gen.buildScriptPath.empty())
                std::cout << "Generated portable build script: " << gen.buildScriptPath.string() << "\n";
            if (!gen.ciWorkflowPath.empty())
                std::cout << "Generated CI workflow: " << gen.ciWorkflowPath.string() << "\n";
            if (!gen.issScriptPath.empty())
                std::cout << "Generated Inno Setup script: " << gen.issScriptPath.string() << "\n";
            return 0;
        }

        const auto res = exporter::ExportBuilder::build(doc, req);
        if (!res.success) {
            std::cerr << "Export failed: " << res.errorMessage << "\n";
            if (!res.buildLog.empty())
                std::cerr << res.buildLog << "\n";
            return 5;
        }
        std::cout << "Export succeeded! Artifacts:\n";
        for (const auto& a : res.artifactPaths)
            std::cout << "  " << a.string() << "\n";
        return 0;
    }

    printUsage();
    return 1;
}
