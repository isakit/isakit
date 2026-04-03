//===- asl-merge.cpp - Merge ASL files with override support --------------===//

#include "aslkit/Lexer/Lexer.h"
#include "aslkit/Parser/Parser.h"
#include <cstdio>
#include <fstream>
#include <map>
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

struct DeclEntry {
  std::string name;
  std::string_view text;
  int fileIndex;
  int order; // insertion order
};

int main(int argc, char **argv) {
  if (argc < 3) {
    std::fprintf(stderr,
                 "usage: asl-merge <file1.asl> [file2.asl ...] -o <out.asl>\n"
                 "\nMerges multiple ASL files. Later files override earlier "
                 "declarations with the same name.\n");
    return 1;
  }

  // Parse arguments.
  std::vector<const char *> inputFiles;
  const char *outputFile = nullptr;
  for (int i = 1; i < argc; i++) {
    if (std::string(argv[i]) == "-o" && i + 1 < argc) {
      outputFile = argv[++i];
    } else {
      inputFiles.push_back(argv[i]);
    }
  }

  if (!outputFile) {
    std::fprintf(stderr, "error: -o <output> required\n");
    return 1;
  }

  // Read and parse all files, keeping the source text alive.
  std::vector<std::string> sources(inputFiles.size());
  std::map<std::string, DeclEntry> declMap;
  std::vector<std::string> insertionOrder;
  int totalDecls = 0;
  int overrides = 0;

  for (size_t fi = 0; fi < inputFiles.size(); fi++) {
    sources[fi] = readFile(inputFiles[fi]);
    if (sources[fi].empty()) {
      std::fprintf(stderr, "error: could not read '%s'\n", inputFiles[fi]);
      return 1;
    }

    aslkit::Lexer lexer(sources[fi], inputFiles[fi]);
    aslkit::Parser parser(lexer);
    aslkit::Specification spec;
    if (parser.parseSpecification(spec)) {
      std::fprintf(stderr, "error: failed to parse '%s'\n", inputFiles[fi]);
      return 1;
    }

    for (auto &decl : spec.decls) {
      std::string_view text(sources[fi].data() + decl->srcStart,
                            decl->srcEnd - decl->srcStart);

      auto it = declMap.find(decl->name);
      if (it != declMap.end()) {
        it->second.text = text;
        it->second.fileIndex = fi;
        overrides++;
      } else {
        insertionOrder.push_back(decl->name);
        declMap[decl->name] = DeclEntry{decl->name, text,
                                        static_cast<int>(fi), totalDecls};
      }
      totalDecls++;
    }
  }

  // Write merged output.
  std::FILE *out = std::fopen(outputFile, "w");
  if (!out) {
    std::fprintf(stderr, "error: could not open '%s' for writing\n",
                 outputFile);
    return 1;
  }

  for (auto &name : insertionOrder) {
    auto &entry = declMap[name];
    std::fwrite(entry.text.data(), 1, entry.text.size(), out);
    std::fputc('\n', out);
  }

  std::fclose(out);

  std::fprintf(stderr, "merged %zu files: %d declarations, %d overrides -> %s\n",
               inputFiles.size(), static_cast<int>(insertionOrder.size()),
               overrides, outputFile);

  return 0;
}
