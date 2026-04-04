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
// RecordType custom assembly format
//===----------------------------------------------------------------------===//

// Parse: !asl.record<"Name", {field1 : T1, field2 : T2}>
mlir::Type RecordType::parse(mlir::AsmParser &parser) {
  std::string name;
  if (parser.parseLess() || parser.parseKeywordOrString(&name) ||
      parser.parseComma() || parser.parseLBrace())
    return {};

  llvm::SmallVector<FieldInfo> fields;
  if (parser.parseOptionalRBrace()) {
    // Parse field list.
    do {
      std::string fieldName;
      mlir::Type fieldType;
      if (parser.parseKeywordOrString(&fieldName) || parser.parseColon() ||
          parser.parseType(fieldType))
        return {};
      FieldInfo fi;
      fi.name = mlir::StringAttr::get(parser.getContext(), fieldName);
      fi.type = fieldType;
      fields.push_back(fi);
    } while (succeeded(parser.parseOptionalComma()));

    if (parser.parseRBrace())
      return {};
  }

  if (parser.parseGreater())
    return {};

  return get(parser.getContext(), name, fields);
}

void RecordType::print(mlir::AsmPrinter &printer) const {
  printer << "<\"" << getName() << "\", {";
  llvm::interleaveComma(getFields(), printer, [&](const FieldInfo &field) {
    printer << field.name.getValue() << " : " << field.type;
  });
  printer << "}>";
}

mlir::LogicalResult
RecordType::verify(llvm::function_ref<mlir::InFlightDiagnostic()> emitError,
                   llvm::StringRef name,
                   llvm::ArrayRef<FieldInfo> fields) {
  // Check for duplicate field names.
  llvm::SmallDenseSet<llvm::StringRef> seen;
  for (auto &field : fields) {
    if (!seen.insert(field.name.getValue()).second)
      return emitError() << "duplicate field name '" << field.name.getValue()
                         << "' in record type '" << name << "'";
  }
  return mlir::success();
}

//===----------------------------------------------------------------------===//
// ExceptionType custom assembly format
//===----------------------------------------------------------------------===//

// Parse: !asl.exception<"Name", {field1 : T1, field2 : T2}>
mlir::Type ExceptionType::parse(mlir::AsmParser &parser) {
  std::string name;
  if (parser.parseLess() || parser.parseKeywordOrString(&name) ||
      parser.parseComma() || parser.parseLBrace())
    return {};

  llvm::SmallVector<FieldInfo> fields;
  if (parser.parseOptionalRBrace()) {
    do {
      std::string fieldName;
      mlir::Type fieldType;
      if (parser.parseKeywordOrString(&fieldName) || parser.parseColon() ||
          parser.parseType(fieldType))
        return {};
      FieldInfo fi;
      fi.name = mlir::StringAttr::get(parser.getContext(), fieldName);
      fi.type = fieldType;
      fields.push_back(fi);
    } while (succeeded(parser.parseOptionalComma()));

    if (parser.parseRBrace())
      return {};
  }

  if (parser.parseGreater())
    return {};

  return get(parser.getContext(), name, fields);
}

void ExceptionType::print(mlir::AsmPrinter &printer) const {
  printer << "<\"" << getName() << "\", {";
  llvm::interleaveComma(getFields(), printer, [&](const FieldInfo &field) {
    printer << field.name.getValue() << " : " << field.type;
  });
  printer << "}>";
}

mlir::LogicalResult ExceptionType::verify(
    llvm::function_ref<mlir::InFlightDiagnostic()> emitError,
    llvm::StringRef name, llvm::ArrayRef<FieldInfo> fields) {
  llvm::SmallDenseSet<llvm::StringRef> seen;
  for (auto &field : fields) {
    if (!seen.insert(field.name.getValue()).second)
      return emitError() << "duplicate field name '" << field.name.getValue()
                         << "' in exception type '" << name << "'";
  }
  return mlir::success();
}
