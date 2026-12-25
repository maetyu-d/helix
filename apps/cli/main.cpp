#include <csignal>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "helix/machine.hpp"
#include "helix/text.hpp"
#ifdef HELIX_HAS_SC
#include "helix/sc/player.hpp"
#include "helix/sc/synthdef.hpp"
#endif
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

using namespace helix;
namespace fs = std::filesystem;

// Command-line text is UTF-8 on POSIX and in the active code page on Windows.
fs::path toPath(const std::string& text) { return fs::path(text); }

enum Exit { kOk = 0, kUsage = 2, kCompile = 3, kRuntime = 4, kTransport = 5, kIo = 6 };

volatile std::sig_atomic_t interrupted = 0;
extern "C" void onInterrupt(int) { interrupted = 1; }

struct Options {
  std::string command, file;
  bool jsonl = false, dryRun = false, assets = false;
  std::optional<uint64_t> until, maxSteps;
  std::string sc, saveState, loadState;
};

int usage(const std::string& problem = {}) {
  if (!problem.empty()) std::cerr << "helix: " << problem << "\n";
  std::cerr << "usage: helix check FILE [--assets]\n"
               "       helix fmt FILE\n"
               "       helix trace FILE (--max-steps N | --until TICK) [--jsonl]\n"
               "       helix run FILE --dry-run (--until TICK | --max-steps N)\n"
               "       helix run FILE --sc 127.0.0.1:PORT --until TICK\n"
               "       helix export FILE (--until TICK | --max-steps N)\n"
               "trace, dry runs and export accept --load-state FILE and --save-state FILE\n";
  return kUsage;
}

std::optional<std::string> readFile(const std::string& path) {
  std::ifstream in(toPath(path), std::ios::binary);
  if (!in) return std::nullopt;
  std::string text;
  char chunk[65536];
  while (in.read(chunk, sizeof chunk) || in.gcount() > 0) {
    text.append(chunk, static_cast<size_t>(in.gcount()));
    if (text.size() > 1024u * 1024u * 1024u) return std::nullopt;
  }
  if (in.bad()) return std::nullopt;
  return text;
}

ProgramPtr load(const Options& o, int& status) {
  std::error_code ec;
  if (fs::is_directory(toPath(o.file), ec)) {
    std::cerr << "helix: " << o.file << " is a directory\n";
    status = kIo;
    return nullptr;
  }
  const auto text = readFile(o.file);
  if (!text) {
    std::cerr << "helix: cannot read " << o.file << "\n";
    status = kIo;
    return nullptr;
  }
  CompileResult r = compile(*text);
  for (const auto& d : r.diagnostics) std::cerr << o.file << ":" << describe(d) << "\n";
  if (!r.program) status = kCompile;
  return r.program;
}

std::string summary(const Machine& m, StopReason reason) {
  const MachineState& s = m.state();
  size_t active = 0;
  for (const auto& w : s.walkers) active += w.status == Status::Active;
  const std::string halt(reason == StopReason::Halted ? haltName(s.halt) : stopReasonName(reason));
  return "{\"schema\":1,\"kind\":\"summary\",\"reason\":" + jsonString(halt) + ",\"tick\":\"" + std::to_string(s.tick) +
         "\",\"instructions\":\"" + std::to_string(s.totals.instructions) + "\",\"events\":\"" + std::to_string(s.totals.events) +
         "\",\"faults\":\"" + std::to_string(s.totals.faults) + "\",\"warnings\":\"" + std::to_string(s.totals.warnings) +
         "\",\"births\":\"" + std::to_string(s.totals.births) + "\",\"active\":" + std::to_string(active) + "}";
}

std::string plainRecord(const TraceRecord& r, const Program& p) {
  if (r.kind != TraceRecord::Kind::Step) return traceJson(r, p);
  std::string out = "t" + std::to_string(r.tick) + " #" + std::to_string(r.walker) + " (" + std::to_string(r.from.x) + "," +
                    std::to_string(r.from.y) + ")->(" + std::to_string(r.to.x) + "," + std::to_string(r.to.y) + ") " +
                    std::string(directionName(r.dir)) + "  " + r.instruction + "  F" + std::to_string(r.fifths) + " O" +
                    std::to_string(r.octaves);
  if (r.popped != 0) out += "  -" + std::to_string(r.popped);
  for (int32_t v : r.pushed) out += " +" + std::to_string(v);
  if (!r.state.empty()) out += "  " + r.state;
  return out;
}

int finishStatus(const Machine& m) {
  const Halt h = m.state().halt;
  return m.state().totals.faults != 0 || h == Halt::Deadlock || h == Halt::Limit ? kRuntime : kOk;
}

// Runs in bounded slices so that output streams and memory stays flat.
int runSilent(const Options& o, ProgramPtr program) {
  const bool tracing = o.command == "trace", exporting = o.command == "export";
  Machine m(program);
  if (!o.loadState.empty()) {
    const auto bytes = readFile(o.loadState);
    if (!bytes) {
      std::cerr << "helix: cannot read " << o.loadState << "\n";
      return kIo;
    }
    std::string error;
    const auto snapshot = Snapshot::deserialise(program, *bytes, error);
    if (!snapshot) {
      std::cerr << "helix: " << o.loadState << ": " << error << "\n";
      return kIo;
    }
    m.restore(*snapshot);
  }
  m.setTracing(tracing);
  const uint64_t bound = o.until.value_or(UINT64_MAX);
  uint64_t remaining = o.maxSteps.value_or(UINT64_MAX);
  StopReason reason = StopReason::Steps;
  for (;;) {
    RunLimits limits;
    limits.maxSteps = std::min<uint64_t>(remaining, 4096);
    limits.interrupt = [] { return interrupted != 0; };
    const uint64_t before = m.state().totals.instructions;
    reason = m.runUntil(bound, limits);
    remaining -= std::min(remaining, m.state().totals.instructions - before);
    if (tracing)
      for (const auto& r : m.drainTrace()) std::cout << (o.jsonl ? traceJson(r, *program) : plainRecord(r, *program)) << "\n";
    for (const auto& e : m.drainEvents())
      if (!tracing && !exporting) std::cout << eventJson(e, *program) << "\n";
    for (const auto& d : m.drainDiagnostics()) std::cerr << describe(d) << "\n";
    if (reason != StopReason::Steps || remaining == 0) break;
  }
  if (exporting) {
    std::vector<Diagnostic> warnings;
    std::cout << m.exportSource(&warnings);
    for (const auto& d : warnings) std::cerr << describe(d) << "\n";
  } else {
    std::cout << summary(m, reason) << "\n";
  }
  std::cout.flush();
  if (!std::cout) return kIo;
  if (!o.saveState.empty()) {
    std::ofstream out(toPath(o.saveState), std::ios::binary | std::ios::trunc);
    out << m.snapshot().serialise();
    out.close();
    if (!out) {
      std::cerr << "helix: cannot write " << o.saveState << "\n";
      return kIo;
    }
  }
  return finishStatus(m);
}

int check(const Options& o, const ProgramPtr& program) {
  if (o.assets) {
#ifdef HELIX_HAS_SC
    const auto problems = sc::checkAssets(*program, fs::absolute(toPath(o.file)).parent_path());
    for (const auto& d : problems) std::cerr << o.file << ": " << describe(d) << "\n";
    if (!problems.empty()) return kIo;
#else
    std::cerr << "helix: this build has no SuperCollider support, so --assets is unavailable\n";
    return kUsage;
#endif
  }
  std::cout << o.file << ": ok, " << program->width << "x" << program->height << ", " << program->walkers.size()
            << " walker(s), " << program->instruments.size() << " instrument(s)\n";
  return kOk;
}

#ifdef HELIX_HAS_SC
int runLive(const Options& o, ProgramPtr program) {
  const size_t colon = o.sc.rfind(':');
  const auto port = colon == std::string::npos ? std::nullopt : parseUnsigned(std::string_view(o.sc).substr(colon + 1), 65535);
  const std::string host = o.sc.substr(0, colon);
  if (!port || *port == 0 || (host != "127.0.0.1" && host != "localhost")) return usage("--sc takes a loopback address such as 127.0.0.1:57110");
  sc::LiveOptions live;
  live.port = static_cast<uint16_t>(*port);
  live.documentDirectory = fs::absolute(toPath(o.file)).parent_path();
  live.until = o.until.value_or(UINT64_MAX);
  live.interrupt = [] { return interrupted != 0; };
  live.report = [](const Diagnostic& d) { std::cerr << describe(d) << "\n"; };
  const sc::LiveResult r = sc::playLive(std::move(program), live);
  std::cout << "{\"schema\":1,\"kind\":\"live-summary\",\"server\":" << jsonString(r.serverVersion) << ",\"started\":\"" << r.started
            << "\",\"ended\":\"" << r.ended << "\",\"late\":\"" << r.late << "\",\"reason\":" << jsonString(r.reason) << "}\n";
  if (!r.transportOk) return kTransport;
  return r.runtimeOk ? kOk : kRuntime;
}
#endif

int run(int argc, char** argv) {
  Options o;
  const std::vector<std::string> args(argv + 1, argv + argc);
  if (args.empty()) return usage();
  if (args[0] == "--version") {
    std::cout << "helix 0.1.0\n";
    return kOk;
  }
  if (args[0] == "--help" || args[0] == "help") {
    usage();
    return kOk;
  }
  o.command = args[0];
  for (size_t i = 1; i < args.size(); ++i) {
    const std::string& a = args[i];
    const auto value = [&]() -> std::optional<std::string> {
      if (i + 1 >= args.size()) return std::nullopt;
      return args[++i];
    };
    if (a == "--jsonl") o.jsonl = true;
    else if (a == "--dry-run") o.dryRun = true;
    else if (a == "--assets") o.assets = true;
    else if (a == "--until" || a == "--max-steps") {
      const auto v = value();
      const auto n = v ? parseUnsigned(*v, UINT64_MAX) : std::nullopt;
      if (!n) return usage(a + " needs an unsigned integer");
      (a == "--until" ? o.until : o.maxSteps) = *n;
    } else if (a == "--sc" || a == "--save-state" || a == "--load-state") {
      const auto v = value();
      if (!v || v->empty()) return usage(a + " needs a value");
      (a == "--sc" ? o.sc : a == "--save-state" ? o.saveState : o.loadState) = *v;
    } else if (a.size() > 1 && a[0] == '-') {
      return usage("unknown option " + a);
    } else if (o.file.empty()) {
      o.file = a;
    } else {
      return usage("unexpected argument " + a);
    }
  }
  const bool known = o.command == "check" || o.command == "fmt" || o.command == "trace" || o.command == "run" || o.command == "export";
  if (!known) return usage("unknown command " + o.command);
  if (o.file.empty()) return usage("a source file is required");
  if ((o.command == "trace" || o.command == "run" || o.command == "export") && !o.until && !o.maxSteps)
    return usage(o.command + " needs a bound, use --until or --max-steps");
  if (o.command == "run" && o.dryRun == !o.sc.empty()) return usage("run needs exactly one of --dry-run and --sc");
  if (!o.sc.empty() && (o.command != "run" || o.maxSteps || !o.saveState.empty() || !o.loadState.empty()))
    return usage("--sc works with run and --until only");
#ifndef HELIX_HAS_SC
  if (!o.sc.empty()) return usage("this build has no SuperCollider support");
#endif

  int status = kOk;
  ProgramPtr program = load(o, status);
  if (!program) return status;
  if (o.command == "check") return check(o, program);
  if (o.command == "fmt") {
    std::cout << formatProgram(*program);
    std::cout.flush();
    return std::cout ? kOk : kIo;
  }
  std::signal(SIGINT, onInterrupt);
  std::signal(SIGTERM, onInterrupt);
#ifdef HELIX_HAS_SC
  if (!o.sc.empty()) return runLive(o, std::move(program));
#endif
  return runSilent(o, std::move(program));
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  std::ios::sync_with_stdio(false);
  try {
    return run(argc, argv);
  } catch (const std::exception& e) {
    std::cerr << "helix: " << e.what() << "\n";
    return kIo;
  }
}
