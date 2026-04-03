//===- asl-parse.cpp - ASL parse and dump tool -----------------------------===//

#include "aslkit/Lexer/Lexer.h"
#include "aslkit/Parser/Parser.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

static std::string readFile(const char *path) {
  std::ifstream file(path);
  if (!file)
    return {};
  std::ostringstream ss;
  ss << file.rdbuf();
  return ss.str();
}

enum Mode { ModeLex, ModeParse };

static int lexCheck(const char *path, const std::string &source) {
  aslkit::Lexer lexer(source, path);
  int errors = 0;
  while (true) {
    auto tok = lexer.next();
    if (tok.is(aslkit::TokenKind::Error)) {
      std::fprintf(stderr, "%s:%u:%u: lex error: '%.*s'\n", path, tok.loc.line,
                   tok.loc.column, static_cast<int>(tok.spelling.size()),
                   tok.spelling.data());
      errors++;
      break;
    }
    if (tok.is(aslkit::TokenKind::Eof))
      break;
  }
  return errors;
}

static int parseCheck(const char *path, const std::string &source) {
  aslkit::Lexer lexer(source, path);
  aslkit::Parser parser(lexer);
  aslkit::Specification spec;
  if (parser.parseSpecification(spec))
    return 1;
  return 0;
}


int main(int argc, char **argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: asl-parse [--check|--parse] <file.asl> ...\n");
    return 1;
  }

  Mode mode = ModeParse;
  int firstFile = 1;
  if (std::string(argv[1]) == "--check") {
    mode = ModeLex;
    firstFile = 2;
  } else if (std::string(argv[1]) == "--parse") {
    mode = ModeParse;
    firstFile = 2;
  }

  int totalErrors = 0;
  int filesProcessed = 0;

  for (int i = firstFile; i < argc; i++) {
    std::string source = readFile(argv[i]);
    if (source.empty()) {
      std::fprintf(stderr, "error: could not read '%s'\n", argv[i]);
      totalErrors++;
      continue;
    }

    filesProcessed++;
    if (mode == ModeLex)
      totalErrors += lexCheck(argv[i], source);
    else
      totalErrors += parseCheck(argv[i], source);
  }

  if (totalErrors == 0)
    std::printf("OK: %d files, no errors\n", filesProcessed);
  else
    std::printf("FAIL: %d error(s) in %d files\n", totalErrors, filesProcessed);

  return totalErrors > 0 ? 1 : 0;
}
