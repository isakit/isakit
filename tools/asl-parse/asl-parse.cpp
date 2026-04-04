//===- asl-parse.cpp - ASL parse and dump tool -----------------------------===//

#include "aslkit/Lexer/Lexer.h"
#include "aslkit/Parser/Parser.h"
#include "aslkit/Sema/Sema.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

static std::string readFile(const char *path) {
  std::ifstream file(path);
  if (!file)
    return {};
  std::ostringstream ss;
  ss << file.rdbuf();
  return ss.str();
}

enum Mode { ModeParse, ModeTypeCheck };

int main(int argc, char **argv) {
  if (argc < 2) {
    std::fprintf(stderr,
                 "usage: asl-parse [--parse|--sema] <file.asl> ...\n");
    return 1;
  }

  Mode mode = ModeParse;
  int firstFile = 1;
  if (std::string(argv[1]) == "--parse") {
    mode = ModeParse;
    firstFile = 2;
  } else if (std::string(argv[1]) == "--sema") {
    mode = ModeTypeCheck;
    firstFile = 2;
  }

  // Parse and optionally type-check: all files go into one Specification
  aslkit::Specification spec;
  std::vector<std::string> sources; // keep alive
  int files = 0;

  for (int i = firstFile; i < argc; i++) {
    sources.push_back(readFile(argv[i]));
    if (sources.back().empty()) {
      std::fprintf(stderr, "error: could not read '%s'\n", argv[i]);
      return 1;
    }
    aslkit::Lexer lexer(sources.back(), argv[i]);
    aslkit::Parser parser(lexer);
    if (parser.parseSpecification(spec)) {
      std::fprintf(stderr, "parse failed: %s\n", argv[i]);
      return 1;
    }
    files++;
  }

  std::printf("parsed %d files, %zu declarations\n", files, spec.decls.size());

  if (mode == ModeTypeCheck) {
    aslkit::Sema sema;
    sema.buildGlobalEnv(spec);
    bool ok = sema.checkAll(spec);
    if (ok)
      std::printf("type check OK\n");
    else
      std::printf("type check FAILED\n");
    return ok ? 0 : 1;
  }

  return 0;
}
