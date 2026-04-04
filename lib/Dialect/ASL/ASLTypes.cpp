//===- ASLTypes.cpp - ASL type implementations ----------------------------===//
//
// This file implements the types for the ASL dialect.
//
//===----------------------------------------------------------------------===//

#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/DialectImplementation.h"
#include "mlir/IR/Types.h"
#include "llvm/ADT/TypeSwitch.h"

using namespace aslkit::asl;

//===----------------------------------------------------------------------===//
// TableGen type definitions
//===----------------------------------------------------------------------===//

#define GET_TYPEDEF_CLASSES
#include "aslkit/Dialect/ASL/ASLTypes.cpp.inc"

//===----------------------------------------------------------------------===//
// Type registration
//===----------------------------------------------------------------------===//

void ASLDialect::registerTypes() {
  addTypes<
#define GET_TYPEDEF_LIST
#include "aslkit/Dialect/ASL/ASLTypes.cpp.inc"
      >();
}

//===----------------------------------------------------------------------===//
// Shared helpers for fielded types (RecordType, ExceptionType)
//===----------------------------------------------------------------------===//

/// Parse: `<"Name", {field1 : T1, field2 : T2}>`
template <typename ConcreteType>
static mlir::Type parseFieldedType(mlir::AsmParser &parser) {
  std::string name;
  if (parser.parseLess() || parser.parseKeywordOrString(&name) ||
      parser.parseComma())
    return {};

  llvm::SmallVector<FieldInfo> fields;
  if (parser.parseCommaSeparatedList(mlir::AsmParser::Delimiter::Braces,
                                     [&]() -> mlir::ParseResult {
    std::string fieldName;
    mlir::Type fieldType;
    if (parser.parseKeywordOrString(&fieldName) || parser.parseColon() ||
        parser.parseType(fieldType))
      return mlir::failure();
    FieldInfo fi;
    fi.name = mlir::StringAttr::get(parser.getContext(), fieldName);
    fi.type = fieldType;
    fields.push_back(fi);
    return mlir::success();
  }))
    return {};

  if (parser.parseGreater())
    return {};

  return ConcreteType::get(parser.getContext(), name, fields);
}

/// Print: `<"Name", {field1 : T1, field2 : T2}>`
static void printFieldedType(mlir::AsmPrinter &printer, llvm::StringRef name,
                             llvm::ArrayRef<FieldInfo> fields) {
  printer << "<\"" << name << "\", {";
  llvm::interleaveComma(fields, printer, [&](const FieldInfo &field) {
    printer << field.name.getValue() << " : " << field.type;
  });
  printer << "}>";
}

/// Verify: no duplicate field names.
static mlir::LogicalResult
verifyFieldedType(llvm::function_ref<mlir::InFlightDiagnostic()> emitError,
                  llvm::StringRef name, llvm::StringRef typeKind,
                  llvm::ArrayRef<FieldInfo> fields) {
  llvm::SmallDenseSet<llvm::StringRef> seen;
  for (auto &field : fields) {
    if (!seen.insert(field.name.getValue()).second)
      return emitError() << "duplicate field name '" << field.name.getValue()
                         << "' in " << typeKind << " type '" << name << "'";
  }
  return mlir::success();
}

//===----------------------------------------------------------------------===//
// RecordType
//===----------------------------------------------------------------------===//

mlir::Type RecordType::parse(mlir::AsmParser &parser) {
  return parseFieldedType<RecordType>(parser);
}

void RecordType::print(mlir::AsmPrinter &printer) const {
  printFieldedType(printer, getName(), getFields());
}

mlir::LogicalResult
RecordType::verify(llvm::function_ref<mlir::InFlightDiagnostic()> emitError,
                   llvm::StringRef name, llvm::ArrayRef<FieldInfo> fields) {
  return verifyFieldedType(emitError, name, "record", fields);
}

//===----------------------------------------------------------------------===//
// ExceptionType
//===----------------------------------------------------------------------===//

mlir::Type ExceptionType::parse(mlir::AsmParser &parser) {
  return parseFieldedType<ExceptionType>(parser);
}

void ExceptionType::print(mlir::AsmPrinter &printer) const {
  printFieldedType(printer, getName(), getFields());
}

mlir::LogicalResult ExceptionType::verify(
    llvm::function_ref<mlir::InFlightDiagnostic()> emitError,
    llvm::StringRef name, llvm::ArrayRef<FieldInfo> fields) {
  return verifyFieldedType(emitError, name, "exception", fields);
}
