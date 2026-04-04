//===- asl-compile.cpp - Compile ASL to C ---------------------------------===//

#include "aslkit/CodeGen/CEmitter.h"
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

int main(int argc, char **argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: asl-compile <file.asl> ... -o <output.c>\n");
    return 1;
  }

  std::vector<const char *> inputFiles;
  const char *outputFile = nullptr;
  for (int i = 1; i < argc; i++) {
    if (std::string(argv[i]) == "-o" && i + 1 < argc)
      outputFile = argv[++i];
    else
      inputFiles.push_back(argv[i]);
  }

  if (!outputFile) {
    std::fprintf(stderr, "error: -o <output> required\n");
    return 1;
  }

  aslkit::Specification spec;
  std::vector<std::string> sources;

  for (auto *path : inputFiles) {
    sources.push_back(readFile(path));
    if (sources.back().empty()) {
      std::fprintf(stderr, "error: could not read '%s'\n", path);
      return 1;
    }
    aslkit::Lexer lexer(sources.back(), path);
    aslkit::Parser parser(lexer);
    if (parser.parseSpecification(spec)) {
      std::fprintf(stderr, "parse failed: %s\n", path);
      return 1;
    }
  }

  std::fprintf(stderr, "parsed %zu declarations\n", spec.decls.size());

  aslkit::Sema sema;
  sema.buildGlobalEnv(spec);
  if (!sema.checkAll(spec)) {
    std::fprintf(stderr, "type check failed\n");
    return 1;
  }

  std::FILE *out = std::fopen(outputFile, "w");
  if (!out) {
    std::fprintf(stderr, "error: could not open '%s'\n", outputFile);
    return 1;
  }

  aslkit::CEmitter emitter(sema.getEnv(), out);
  emitter.emitSpecification(spec);

  std::fclose(out);
  std::fprintf(stderr, "wrote %s\n", outputFile);
  return 0;
}
