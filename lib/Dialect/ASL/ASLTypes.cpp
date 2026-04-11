#include "slkit/Dialect/ASL/ASLTypes.h"
#include "slkit/Dialect/ASL/ASLDialect.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/DialectImplementation.h"
#include "llvm/ADT/TypeSwitch.h"

using namespace mlir;

// EnumType: !asl.enum<"A", "B", "C">

mlir::Type slkit::asl::EnumType::parse(AsmParser &parser) {
  if (parser.parseLess())
    return {};
  SmallVector<StringAttr> labels;
  if (parser.parseCommaSeparatedList([&]() -> ParseResult {
        StringAttr label;
        if (parser.parseAttribute(label))
          return failure();
        labels.push_back(label);
        return success();
      }))
    return {};
  if (parser.parseGreater())
    return {};
  return get(parser.getContext(), labels);
}

void slkit::asl::EnumType::print(AsmPrinter &printer) const {
  printer << '<';
  llvm::interleaveComma(getLabels(), printer);
  printer << '>';
}

// TupleType: !asl.tuple<!asl.int, !asl.bits<32>>

mlir::Type slkit::asl::TupleType::parse(AsmParser &parser) {
  if (parser.parseLess())
    return {};
  SmallVector<Type> types;
  if (parser.parseCommaSeparatedList([&]() -> ParseResult {
        Type type;
        if (parser.parseType(type))
          return failure();
        types.push_back(type);
        return success();
      }))
    return {};
  if (parser.parseGreater())
    return {};
  return get(parser.getContext(), types);
}

void slkit::asl::TupleType::print(AsmPrinter &printer) const {
  printer << '<';
  llvm::interleaveComma(getTypes(), printer);
  printer << '>';
}

// Helper for record-like types: !asl.record<"N": !asl.bits<1>, "Z": i1>

static Type parseFieldsType(
    AsmParser &parser,
    llvm::function_ref<Type(MLIRContext *, ArrayRef<StringAttr>,
                            ArrayRef<Type>)>
        build) {
  if (parser.parseLess())
    return {};
  SmallVector<StringAttr> names;
  SmallVector<Type> types;
  if (parser.parseCommaSeparatedList([&]() -> ParseResult {
        StringAttr name;
        Type type;
        if (parser.parseAttribute(name) || parser.parseColon() ||
            parser.parseType(type))
          return failure();
        names.push_back(name);
        types.push_back(type);
        return success();
      }))
    return {};
  if (parser.parseGreater())
    return {};
  return build(parser.getContext(), names, types);
}

static void printFieldsType(AsmPrinter &printer, ArrayRef<StringAttr> names,
                            ArrayRef<Type> types) {
  printer << '<';
  for (size_t i = 0; i < names.size(); ++i) {
    if (i > 0)
      printer << ", ";
    printer << names[i] << ": " << types[i];
  }
  printer << '>';
}

mlir::Type slkit::asl::RecordType::parse(AsmParser &parser) {
  return parseFieldsType(
      parser, [](MLIRContext *ctx, auto names, auto types) -> Type {
        return RecordType::get(ctx, names, types);
      });
}
void slkit::asl::RecordType::print(AsmPrinter &printer) const {
  printFieldsType(printer, getFieldNames(), getFieldTypes());
}

mlir::Type slkit::asl::ExceptionType::parse(AsmParser &parser) {
  return parseFieldsType(
      parser, [](MLIRContext *ctx, auto names, auto types) -> Type {
        return ExceptionType::get(ctx, names, types);
      });
}
void slkit::asl::ExceptionType::print(AsmPrinter &printer) const {
  printFieldsType(printer, getFieldNames(), getFieldTypes());
}

mlir::Type slkit::asl::CollectionType::parse(AsmParser &parser) {
  return parseFieldsType(
      parser, [](MLIRContext *ctx, auto names, auto types) -> Type {
        return CollectionType::get(ctx, names, types);
      });
}
void slkit::asl::CollectionType::print(AsmPrinter &printer) const {
  printFieldsType(printer, getFieldNames(), getFieldTypes());
}

// ArrayType: !asl.array<!asl.bits<32>, 16 : i64>

mlir::Type slkit::asl::ArrayType::parse(AsmParser &parser) {
  Type elementType;
  Attribute index;
  if (parser.parseLess() || parser.parseType(elementType) ||
      parser.parseComma() || parser.parseAttribute(index) ||
      parser.parseGreater())
    return {};
  return get(parser.getContext(), elementType, index);
}

void slkit::asl::ArrayType::print(AsmPrinter &printer) const {
  printer << '<' << getElementType() << ", " << getIndex() << '>';
}

