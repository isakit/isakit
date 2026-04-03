//===- asl-parse.cpp - ASL parse and dump tool -----------------------------===//

#include "aslkit/Lexer/Lexer.h"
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

enum Mode { ModeDump, ModeCheck };

static int dumpTokens(const char *path, const std::string &source) {
  aslkit::Lexer lexer(source, path);
  while (true) {
    auto tok = lexer.next();
    std::printf("%u:%u %-16s '%.*s'\n", tok.loc.line, tok.loc.column,
                aslkit::tokenKindName(tok.kind),
                static_cast<int>(tok.spelling.size()), tok.spelling.data());
    if (tok.is(aslkit::TokenKind::Eof) || tok.is(aslkit::TokenKind::Error))
      break;
  }
  return 0;
}

static int checkTokens(const char *path, const std::string &source) {
  aslkit::Lexer lexer(source, path);
  int errors = 0;
  while (true) {
    auto tok = lexer.next();
    if (tok.is(aslkit::TokenKind::Error)) {
      std::fprintf(stderr, "%s:%u:%u: error: unexpected character '%.*s'\n",
                   path, tok.loc.line, tok.loc.column,
                   static_cast<int>(tok.spelling.size()), tok.spelling.data());
      errors++;
      break;
    }
    if (tok.is(aslkit::TokenKind::Eof))
      break;
  }
  return errors;
}

int main(int argc, char **argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: asl-parse [--check] <file.asl> ...\n");
    return 1;
  }

  Mode mode = ModeDump;
  int firstFile = 1;
  if (std::string(argv[1]) == "--check") {
    mode = ModeCheck;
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
    if (mode == ModeDump)
      dumpTokens(argv[i], source);
    else
      totalErrors += checkTokens(argv[i], source);
  }

  if (mode == ModeCheck) {
    if (totalErrors == 0)
      std::printf("OK: lexed %d files with no errors\n", filesProcessed);
    else
      std::printf("FAIL: %d error(s) in %d files\n", totalErrors,
                  filesProcessed);
  }

  return totalErrors > 0 ? 1 : 0;
}
