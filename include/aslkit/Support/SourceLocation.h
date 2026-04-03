//===- SourceLocation.h - Source location types -----------------*- C++ -*-===//
//
// This file defines types for tracking source locations in ASL files.
//
//===----------------------------------------------------------------------===//

#ifndef ASLKIT_SUPPORT_SOURCELOCATION_H
#define ASLKIT_SUPPORT_SOURCELOCATION_H

#include <cstdint>
#include <string>
#include <string_view>

namespace aslkit {

/// A location in a source file.
struct SourceLocation {
  std::string_view filename;
  uint32_t line = 0;
  uint32_t column = 0;

  bool isValid() const { return line > 0; }
};

/// A range in a source file.
struct SourceRange {
  SourceLocation start;
  SourceLocation end;
};

/// Owns the contents of a source file and provides access by line.
class SourceFile {
public:
  SourceFile(std::string filename, std::string contents)
      : filename(std::move(filename)), contents(std::move(contents)) {}

  std::string_view getFilename() const { return filename; }
  std::string_view getContents() const { return contents; }

private:
  std::string filename;
  std::string contents;
};

} // namespace aslkit

#endif // ASLKIT_SUPPORT_SOURCELOCATION_H
