//===- Reader.cpp - Reader for serialized ISA ASTs ------------------------===//
//
// The format is described in spec/x86_64/serialize/iii_serialize.ml. The
// reader pulls one MessagePack object at a time and checks the tag and arity
// of every node. Since an option is nil or its value, each node can also be
// read from an object that was already pulled. After the first error, every
// read yields nil so that the reader unwinds without further diagnostics.
// Nesting is limited so that malformed input cannot exhaust the stack of the
// reader or of later passes over the AST.
//
//===----------------------------------------------------------------------===//

#include "isakit/Intel/Reader.h"

#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/Twine.h"
#include "llvm/BinaryFormat/MsgPackReader.h"

#include <limits>

using namespace isakit::intel;
using llvm::ArrayRef;
using llvm::SmallVector;
using llvm::StringRef;
using llvm::msgpack::Object;
using MPType = llvm::msgpack::Type;

namespace {

/// The deepest nesting of nodes accepted. The x86-64 specification nests
/// less than 100 deep.
constexpr unsigned maxDepth = 1000;

/// The tag of a variant and the number of fields that follow it.
struct Tag {
  int64_t value = -1;
  size_t fields = 0;
};

class Reader {
public:
  explicit Reader(Program &program)
      : program(program), input(program.getInput().getMemBufferRef()) {}

  llvm::Error run();

private:
  Program &program;
  llvm::msgpack::Reader input;
  std::string error;
  size_t entry = 0;
  unsigned depth = 0;
  /// The names and tags of the identifiers read, where -1 stands for no tag.
  llvm::DenseSet<std::pair<StringRef, int64_t>> identKeys;

  /// Tracks the nesting depth for the lifetime of a node being read.
  class DepthGuard {
  public:
    explicit DepthGuard(Reader &reader) : reader(reader) {
      if (++reader.depth > maxDepth)
        reader.fail("nesting deeper than " + llvm::Twine(maxDepth));
    }
    ~DepthGuard() { --reader.depth; }

  private:
    Reader &reader;
  };

  bool failed() const { return !error.empty(); }

  void fail(const llvm::Twine &message) {
    if (error.empty())
      error = message.str();
  }

  static bool isNil(const Object &object) { return object.Kind == MPType::Nil; }

  Object nil() {
    Object object;
    object.Kind = MPType::Nil;
    return object;
  }

  Object next() {
    if (failed())
      return nil();
    Object object;
    llvm::Expected<bool> more = input.read(object);
    if (!more) {
      fail(llvm::toString(more.takeError()));
      return nil();
    }
    if (!*more) {
      fail("unexpected end of input");
      return nil();
    }
    return object;
  }

  int64_t asInt(const Object &object) {
    if (object.Kind == MPType::Int)
      return object.Int;
    if (object.Kind == MPType::UInt && object.UInt <= INT64_MAX)
      return static_cast<int64_t>(object.UInt);
    fail("expected an integer");
    return 0;
  }

  int64_t readInt() { return asInt(next()); }

  int32_t readInt32(StringRef what) {
    int64_t value = readInt();
    if (value < std::numeric_limits<int32_t>::min() ||
        value > std::numeric_limits<int32_t>::max()) {
      fail(what + " out of range: " + llvm::Twine(value));
      return 0;
    }
    return static_cast<int32_t>(value);
  }

  StringRef asString(const Object &object) {
    if (object.Kind == MPType::String)
      return object.Raw;
    fail("expected a string");
    return {};
  }

  StringRef readString() { return asString(next()); }

  /// Reads a decimal integer of arbitrary size in canonical form: an optional
  /// minus sign and digits without leading zeros, and zero without a sign.
  StringRef readBigInt(StringRef what) {
    StringRef text = readString();
    StringRef digits = text;
    bool negative = digits.consume_front("-");
    if (!failed() && (digits.empty() || !llvm::all_of(digits, llvm::isDigit) ||
                      (digits.size() > 1 && digits.front() == '0') ||
                      (negative && digits == "0")))
      fail("malformed " + what + " " + text);
    return text;
  }

  bool readBool() {
    Object object = next();
    if (object.Kind == MPType::Boolean)
      return object.Bool;
    fail("expected a boolean");
    return false;
  }

  size_t asArray(const Object &object) {
    if (object.Kind == MPType::Array)
      return object.Length;
    fail("expected an array");
    return 0;
  }

  void expectArray(const Object &object, size_t length, StringRef what) {
    size_t actual = asArray(object);
    if (!failed() && actual != length)
      fail("expected " + llvm::Twine(length) + " elements in " + what +
           ", found " + llvm::Twine(actual));
  }

  Tag asTag(const Object &object) {
    if (object.Kind == MPType::Int || object.Kind == MPType::UInt)
      return {asInt(object), 0};
    size_t length = asArray(object);
    if (failed())
      return {};
    if (length == 0) {
      fail("expected a tagged value");
      return {};
    }
    return {readInt(), length - 1};
  }

  void expectFields(const Tag &tag, size_t fields, StringRef what) {
    if (!failed() && tag.fields != fields)
      fail("expected " + llvm::Twine(fields) + " fields in " + what + " " +
           llvm::Twine(tag.value) + ", found " + llvm::Twine(tag.fields));
  }

  void badTag(const Tag &tag, StringRef what) {
    fail("unknown " + what + " tag " + llvm::Twine(tag.value));
  }

  template <typename E> E readEnum(int64_t count, StringRef what) {
    int64_t value = readInt();
    if (!failed() && (value < 0 || value >= count)) {
      fail("invalid " + what + " " + llvm::Twine(value));
      return E();
    }
    return static_cast<E>(value);
  }

  template <typename T, typename F>
  ArrayRef<T> asList(const Object &head, F readElement) {
    size_t length = asArray(head);
    SmallVector<T, 8> elements;
    for (size_t i = 0; i < length && !failed(); ++i)
      elements.push_back(readElement());
    if (failed())
      return {};
    return program.copy(ArrayRef<T>(elements));
  }

  template <typename T, typename F> ArrayRef<T> readList(F readElement) {
    return asList<T>(next(), readElement);
  }

  const Ident *asIdent(const Object &object) {
    int64_t index = asInt(object);
    if (failed())
      return nullptr;
    if (index < 0 || static_cast<size_t>(index) >= program.getIdents().size()) {
      fail("undefined identifier index " + llvm::Twine(index));
      return nullptr;
    }
    return program.getIdents()[index];
  }

  const Ident *readIdent() { return asIdent(next()); }

  const Ident *readOptionalIdent() {
    Object object = next();
    return isNil(object) ? nullptr : asIdent(object);
  }

  ArrayRef<const Ident *> readIdents() {
    return readList<const Ident *>([&] { return readIdent(); });
  }

  CanThrow readCanThrow() { return readEnum<CanThrow>(3, "exception marker"); }

  Ident *readIdentEntry();
  Position readPosition();
  Location readLocation() { return asLocation(next()); }
  Location asLocation(const Object &head);
  Value readValue() { return asValue(next()); }
  Value asValue(const Object &head);
  Slice readSlice();
  ArrayRef<Slice> readSlices() {
    return readList<Slice>([&] { return readSlice(); });
  }
  Pattern readPattern();
  ArrayRef<Pattern> readPatterns() {
    return readList<Pattern>([&] { return readPattern(); });
  }
  ArrayRef<Argument> readArguments();

  const Type *readType() { return asType(next()); }
  const Type *asType(const Object &head);
  const Type *readOptionalType() {
    Object object = next();
    return isNil(object) ? nullptr : asType(object);
  }
  SetRange readSetRange();

  Expr *readExpr() { return asExpr(next()); }
  Expr *asExpr(const Object &head);
  Expr *readExprDesc(const Tag &tag);
  Expr *readOptionalExpr() {
    Object object = next();
    return isNil(object) ? nullptr : asExpr(object);
  }
  ArrayRef<Expr *> readExprs() {
    return readList<Expr *>([&] { return readExpr(); });
  }

  LExpr *readLExpr();
  LExpr *readLExprDesc(const Tag &tag);

  DeclItem readDeclItem();
  Block asBlock(const Object &head);
  const Block *readOptionalBlock();
  Stmt *readStmt();
  Stmt *readStmtDesc(const Tag &tag);
  ArrayRef<Stmt *> readStmts() {
    return readList<Stmt *>([&] { return readStmt(); });
  }

  FunctionType readFunctionType();
  Decl *readDecl();
  Decl *readDeclDesc(const Tag &tag);
};

Ident *Reader::readIdentEntry() {
  expectArray(next(), 2, "identifier");
  auto *ident = program.create<Ident>();
  ident->name = readString();
  Object tag = next();
  if (!isNil(tag)) {
    int64_t value = asInt(tag);
    if (!failed() && (value < 0 || value > UINT32_MAX))
      fail("identifier tag out of range: " + llvm::Twine(value));
    ident->tag = static_cast<uint32_t>(value);
  }
  if (failed())
    return nullptr;
  int64_t key = ident->tag ? int64_t(*ident->tag) : -1;
  if (!identKeys.insert({ident->name, key}).second) {
    fail("duplicate identifier " + ident->name +
         (ident->tag ? "." + llvm::Twine(*ident->tag) : llvm::Twine()));
    return nullptr;
  }
  return ident;
}

Position Reader::readPosition() {
  expectArray(next(), 4, "position");
  Position pos;
  int64_t file = readInt();
  pos.line = readInt32("line");
  pos.column = readInt32("column");
  pos.offset = readInt();
  if (failed())
    return Position();
  if (file < 0 || static_cast<size_t>(file) >= program.getFiles().size()) {
    fail("undefined file index " + llvm::Twine(file));
    return Position();
  }
  if (pos.offset < 0) {
    fail("offset out of range: " + llvm::Twine(pos.offset));
    return Position();
  }
  pos.file = static_cast<uint32_t>(file);
  return pos;
}

Location Reader::asLocation(const Object &head) {
  DepthGuard guard(*this);
  Tag tag = asTag(head);
  Location loc;
  switch (tag.value) {
  case 0:
    expectFields(tag, 0, "location");
    loc.kind = Location::Kind::Unknown;
    break;
  case 1: {
    expectFields(tag, 2, "location");
    loc.kind = Location::Kind::Int;
    loc.label = readString();
    Object inner = next();
    if (!isNil(inner)) {
      auto *l = program.create<Location>();
      *l = asLocation(inner);
      loc.inner = l;
    }
    break;
  }
  case 2: {
    expectFields(tag, 1, "location");
    loc.kind = Location::Kind::Generated;
    auto *l = program.create<Location>();
    *l = readLocation();
    loc.inner = l;
    break;
  }
  case 3:
    expectFields(tag, 2, "location");
    loc.kind = Location::Kind::Range;
    loc.start = readPosition();
    loc.end = readPosition();
    break;
  default:
    badTag(tag, "location");
  }
  return failed() ? Location() : loc;
}

Value Reader::asValue(const Object &head) {
  DepthGuard guard(*this);
  Tag tag = asTag(head);
  Value value;
  if (tag.value < 0 || tag.value > 8) {
    badTag(tag, "value");
    return value;
  }
  value.kind = static_cast<Value::Kind>(tag.value);
  switch (value.kind) {
  case Value::Kind::Bool:
    expectFields(tag, 1, "value");
    value.boolValue = readBool();
    break;
  case Value::Kind::Enum:
    expectFields(tag, 2, "value");
    value.label = readIdent();
    value.index = readInt();
    break;
  case Value::Kind::Int:
    expectFields(tag, 1, "value");
    value.text = readBigInt("integer");
    break;
  case Value::Kind::Bits:
  case Value::Kind::IntN:
    expectFields(tag, 2, "value");
    value.width = readInt();
    value.text = readBigInt("integer");
    break;
  case Value::Kind::Mask:
    expectFields(tag, 3, "value");
    value.width = readInt();
    value.text = readBigInt("integer");
    value.second = readBigInt("integer");
    break;
  case Value::Kind::Slice:
    expectFields(tag, 2, "value");
    value.text = readBigInt("integer");
    value.second = readBigInt("integer");
    break;
  case Value::Kind::String:
    expectFields(tag, 1, "value");
    value.text = readString();
    break;
  case Value::Kind::Tuple:
    expectFields(tag, 1, "value");
    value.elements = readList<Value>([&] { return readValue(); });
    break;
  }
  if (!failed() && value.width < 0)
    fail("negative width " + llvm::Twine(value.width));
  return value;
}

Slice Reader::readSlice() {
  Tag tag = asTag(next());
  Slice slice;
  if (tag.value < 0 || tag.value > 4) {
    badTag(tag, "slice");
    return slice;
  }
  slice.kind = static_cast<Slice::Kind>(tag.value);
  expectFields(tag, slice.kind == Slice::Kind::Single ? 1 : 2, "slice");
  slice.first = readExpr();
  if (slice.kind != Slice::Kind::Single)
    slice.second = readExpr();
  return slice;
}

Pattern Reader::readPattern() {
  DepthGuard guard(*this);
  Tag tag = asTag(next());
  Pattern pattern;
  if (tag.value < 0 || tag.value > 6) {
    badTag(tag, "pattern");
    return pattern;
  }
  pattern.kind = static_cast<Pattern::Kind>(tag.value);
  switch (pattern.kind) {
  case Pattern::Kind::Lit:
    expectFields(tag, 1, "pattern");
    pattern.value = readValue();
    break;
  case Pattern::Kind::Const:
    expectFields(tag, 1, "pattern");
    pattern.name = readIdent();
    break;
  case Pattern::Kind::Wildcard:
    expectFields(tag, 0, "pattern");
    break;
  case Pattern::Kind::Tuple:
  case Pattern::Kind::Set:
    expectFields(tag, 1, "pattern");
    pattern.elements = readPatterns();
    break;
  case Pattern::Kind::Range:
    expectFields(tag, 2, "pattern");
    pattern.first = readExpr();
    pattern.second = readExpr();
    break;
  case Pattern::Kind::Single:
    expectFields(tag, 1, "pattern");
    pattern.first = readExpr();
    break;
  }
  return pattern;
}

ArrayRef<Argument> Reader::readArguments() {
  return readList<Argument>([&] {
    expectArray(next(), 2, "argument");
    Argument arg;
    arg.name = readOptionalIdent();
    arg.value = readExpr();
    return arg;
  });
}

SetRange Reader::readSetRange() {
  Tag tag = asTag(next());
  SetRange range;
  switch (tag.value) {
  case 0:
    expectFields(tag, 1, "set range");
    range.low = readExpr();
    break;
  case 1:
    expectFields(tag, 2, "set range");
    range.isRange = true;
    range.low = readOptionalExpr();
    range.high = readOptionalExpr();
    break;
  default:
    badTag(tag, "set range");
  }
  return range;
}

const Type *Reader::asType(const Object &head) {
  DepthGuard guard(*this);
  Tag tag = asTag(head);
  if (failed())
    return nullptr;
  switch (tag.value) {
  case 0: {
    expectFields(tag, 1, "type");
    auto *t = program.create<IntegerType>();
    Object ranges = next();
    if (!isNil(ranges)) {
      t->constrained = true;
      t->ranges = asList<SetRange>(ranges, [&] { return readSetRange(); });
    }
    return failed() ? nullptr : t;
  }
  case 1: {
    expectFields(tag, 2, "type");
    auto *t = program.create<BitsType>();
    t->width = readExpr();
    t->fields = readList<BitField>([&] {
      expectArray(next(), 2, "bitfield");
      BitField field;
      field.slices = readSlices();
      field.name = readIdent();
      return field;
    });
    return failed() ? nullptr : t;
  }
  case 2: {
    expectFields(tag, 2, "type");
    auto *t = program.create<ConstructorType>();
    t->name = readIdent();
    t->args = readExprs();
    return failed() ? nullptr : t;
  }
  case 3: {
    expectFields(tag, 1, "type");
    auto *t = program.create<OfExprType>();
    t->expr = readExpr();
    return failed() ? nullptr : t;
  }
  case 4: {
    expectFields(tag, 2, "type");
    auto *t = program.create<ArrayType>();
    Tag index = asTag(next());
    expectFields(index, 1, "index type");
    if (index.value == 0) {
      t->index.isEnum = true;
      t->index.enumName = readIdent();
    } else if (index.value == 1) {
      t->index.size = readExpr();
    } else {
      badTag(index, "index type");
    }
    t->element = readType();
    return failed() ? nullptr : t;
  }
  case 5: {
    expectFields(tag, 1, "type");
    auto *t = program.create<TupleType>();
    t->elements = readList<const Type *>([&] { return readType(); });
    return failed() ? nullptr : t;
  }
  default:
    badTag(tag, "type");
    return nullptr;
  }
}

Expr *Reader::asExpr(const Object &head) {
  DepthGuard guard(*this);
  Expr *expr = readExprDesc(asTag(head));
  return failed() ? nullptr : expr;
}

Expr *Reader::readExprDesc(const Tag &tag) {
  if (failed())
    return nullptr;
  switch (tag.value) {
  case 0: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<IfExpr>();
    e->branches = readList<ElsIfExpr>([&] {
      expectArray(next(), 2, "elsif");
      ElsIfExpr branch;
      branch.cond = readExpr();
      branch.value = readExpr();
      return branch;
    });
    e->elseValue = readExpr();
    return e;
  }
  case 1: {
    expectFields(tag, 4, "expression");
    auto *e = program.create<LetExpr>();
    e->name = readIdent();
    e->type = readType();
    e->value = readExpr();
    e->body = readExpr();
    return e;
  }
  case 2: {
    expectFields(tag, 3, "expression");
    auto *e = program.create<AssertExpr>();
    e->cond = readExpr();
    e->value = readExpr();
    e->loc = readLocation();
    return e;
  }
  case 3: {
    expectFields(tag, 3, "expression");
    auto *e = program.create<BinopExpr>();
    e->lhs = readExpr();
    e->op = readEnum<Binop>(27, "binary operator");
    e->rhs = readExpr();
    return e;
  }
  case 4: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<UnopExpr>();
    e->op = readEnum<Unop>(2, "unary operator");
    e->operand = readExpr();
    return e;
  }
  case 5: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<FieldExpr>();
    e->base = readExpr();
    e->field = readIdent();
    return e;
  }
  case 6: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<FieldsExpr>();
    e->base = readExpr();
    e->fields = readIdents();
    return e;
  }
  case 7: {
    expectFields(tag, 3, "expression");
    auto *e = program.create<SlicesExpr>();
    e->type = readType();
    e->base = readExpr();
    e->slices = readSlices();
    return e;
  }
  case 8: {
    expectFields(tag, 3, "expression");
    auto *e = program.create<WithChangesExpr>();
    e->type = readType();
    e->base = readExpr();
    e->changes = readList<ChangeAssign>([&] {
      expectArray(next(), 2, "change");
      ChangeAssign assign;
      Tag change = asTag(next());
      expectFields(change, 1, "change");
      if (change.value == 0) {
        assign.change.isField = true;
        assign.change.field = readIdent();
      } else if (change.value == 1) {
        assign.change.slices = readSlices();
      } else {
        badTag(change, "change");
      }
      assign.value = readExpr();
      return assign;
    });
    return e;
  }
  case 9: {
    expectFields(tag, 3, "expression");
    auto *e = program.create<RecordExpr>();
    e->name = readIdent();
    e->typeArgs = readArguments();
    e->fields = readList<FieldAssign>([&] {
      expectArray(next(), 2, "field assignment");
      FieldAssign assign;
      assign.field = readIdent();
      assign.value = readExpr();
      return assign;
    });
    return e;
  }
  case 10: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<ArrayInitExpr>();
    e->type = readType();
    e->elements = readExprs();
    return e;
  }
  case 11: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<InExpr>();
    e->operand = readExpr();
    e->pattern = readPattern();
    return e;
  }
  case 12: {
    expectFields(tag, 1, "expression");
    auto *e = program.create<VarExpr>();
    e->name = readIdent();
    return e;
  }
  case 13: {
    expectFields(tag, 1, "expression");
    auto *e = program.create<TupleExpr>();
    e->elements = readExprs();
    return e;
  }
  case 14: {
    expectFields(tag, 1, "expression");
    auto *e = program.create<UnknownExpr>();
    e->type = readType();
    return e;
  }
  case 15: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<AsTypeExpr>();
    e->operand = readExpr();
    e->type = readType();
    return e;
  }
  case 16: {
    expectFields(tag, 4, "expression");
    auto *e = program.create<UApplyExpr>();
    e->callee = readExpr();
    e->arraySyntax = readBool();
    e->args = readArguments();
    e->throws = readCanThrow();
    return e;
  }
  case 17: {
    expectFields(tag, 4, "expression");
    auto *e = program.create<TApplyExpr>();
    e->name = readIdent();
    e->typeArgs = readExprs();
    e->args = readExprs();
    e->throws = readCanThrow();
    return e;
  }
  case 18: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<ConcatExpr>();
    e->widths = readExprs();
    e->elements = readExprs();
    return e;
  }
  case 19: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<ArrayExpr>();
    e->base = readExpr();
    e->index = readExpr();
    return e;
  }
  case 20: {
    expectFields(tag, 1, "expression");
    auto *e = program.create<SliceExpr>();
    e->slice = readSlice();
    return e;
  }
  case 21: {
    expectFields(tag, 1, "expression");
    auto *e = program.create<LitExpr>();
    e->value = readValue();
    return e;
  }
  default:
    badTag(tag, "expression");
    return nullptr;
  }
}

LExpr *Reader::readLExpr() {
  DepthGuard guard(*this);
  LExpr *lexpr = readLExprDesc(asTag(next()));
  return failed() ? nullptr : lexpr;
}

LExpr *Reader::readLExprDesc(const Tag &tag) {
  if (failed())
    return nullptr;
  switch (tag.value) {
  case 0:
    expectFields(tag, 0, "l-expression");
    return program.create<WildcardLExpr>();
  case 1: {
    expectFields(tag, 1, "l-expression");
    auto *l = program.create<VarLExpr>();
    l->name = readIdent();
    return l;
  }
  case 2: {
    expectFields(tag, 2, "l-expression");
    auto *l = program.create<FieldLExpr>();
    l->base = readLExpr();
    l->field = readIdent();
    return l;
  }
  case 3: {
    expectFields(tag, 2, "l-expression");
    auto *l = program.create<FieldsLExpr>();
    l->base = readLExpr();
    l->fields = readIdents();
    return l;
  }
  case 4: {
    expectFields(tag, 3, "l-expression");
    auto *l = program.create<SlicesLExpr>();
    l->type = readType();
    l->base = readLExpr();
    l->slices = readSlices();
    return l;
  }
  case 5: {
    expectFields(tag, 2, "l-expression");
    auto *l = program.create<BitTupleLExpr>();
    l->widths = readExprs();
    l->elements = readList<LExpr *>([&] { return readLExpr(); });
    return l;
  }
  case 6: {
    expectFields(tag, 1, "l-expression");
    auto *l = program.create<TupleLExpr>();
    l->elements = readList<LExpr *>([&] { return readLExpr(); });
    return l;
  }
  case 7: {
    expectFields(tag, 2, "l-expression");
    auto *l = program.create<ArrayLExpr>();
    l->base = readLExpr();
    l->index = readExpr();
    return l;
  }
  case 8: {
    expectFields(tag, 4, "l-expression");
    auto *l = program.create<WriteLExpr>();
    l->setter = readIdent();
    l->typeArgs = readExprs();
    l->args = readExprs();
    l->throws = readCanThrow();
    return l;
  }
  case 9: {
    expectFields(tag, 5, "l-expression");
    auto *l = program.create<ReadWriteLExpr>();
    l->getter = readIdent();
    l->setter = readIdent();
    l->typeArgs = readExprs();
    l->args = readExprs();
    l->throws = readCanThrow();
    return l;
  }
  default:
    badTag(tag, "l-expression");
    return nullptr;
  }
}

DeclItem Reader::readDeclItem() {
  DepthGuard guard(*this);
  Tag tag = asTag(next());
  DeclItem item;
  switch (tag.value) {
  case 0:
    expectFields(tag, 2, "declaration item");
    item.kind = DeclItem::Kind::Var;
    item.name = readIdent();
    item.type = readOptionalType();
    break;
  case 1:
    expectFields(tag, 1, "declaration item");
    item.kind = DeclItem::Kind::Tuple;
    item.elements = readList<DeclItem>([&] { return readDeclItem(); });
    break;
  case 2:
    expectFields(tag, 1, "declaration item");
    item.kind = DeclItem::Kind::BitTuple;
    item.fields = readList<BitTupleItem>([&] {
      expectArray(next(), 2, "bit tuple item");
      BitTupleItem field;
      field.name = readOptionalIdent();
      field.type = readType();
      return field;
    });
    break;
  case 3:
    expectFields(tag, 1, "declaration item");
    item.kind = DeclItem::Kind::Wildcard;
    item.type = readOptionalType();
    break;
  default:
    badTag(tag, "declaration item");
  }
  return item;
}

Block Reader::asBlock(const Object &head) {
  expectArray(head, 2, "block");
  Block block;
  block.stmts = readStmts();
  block.loc = readLocation();
  return block;
}

const Block *Reader::readOptionalBlock() {
  Object object = next();
  if (isNil(object))
    return nullptr;
  auto *block = program.create<Block>();
  *block = asBlock(object);
  return block;
}

Stmt *Reader::readStmt() {
  DepthGuard guard(*this);
  Stmt *stmt = readStmtDesc(asTag(next()));
  Location loc = readLocation();
  if (failed() || !stmt)
    return nullptr;
  stmt->loc = loc;
  return stmt;
}

/// Reads the fields of a statement before its location, which every
/// statement has as its last field.
Stmt *Reader::readStmtDesc(const Tag &tag) {
  if (failed())
    return nullptr;
  switch (tag.value) {
  case 0: {
    expectFields(tag, 2, "statement");
    auto *s = program.create<BlockStmt>();
    s->stmts = readStmts();
    return s;
  }
  case 1: {
    expectFields(tag, 4, "statement");
    auto *s = program.create<VarDeclStmt>();
    s->constant = readBool();
    s->item = readDeclItem();
    s->init = readExpr();
    return s;
  }
  case 2: {
    expectFields(tag, 3, "statement");
    auto *s = program.create<AssignStmt>();
    s->target = readLExpr();
    s->value = readExpr();
    return s;
  }
  case 3: {
    expectFields(tag, 2, "statement");
    auto *s = program.create<ReturnStmt>();
    s->value = readExpr();
    return s;
  }
  case 4: {
    expectFields(tag, 2, "statement");
    auto *s = program.create<AssertStmt>();
    s->cond = readExpr();
    return s;
  }
  case 5: {
    expectFields(tag, 2, "statement");
    auto *s = program.create<ThrowStmt>();
    s->value = readExpr();
    return s;
  }
  case 6: {
    expectFields(tag, 4, "statement");
    auto *s = program.create<UCallStmt>();
    s->name = readIdent();
    s->args = readArguments();
    s->throws = readCanThrow();
    return s;
  }
  case 7: {
    expectFields(tag, 5, "statement");
    auto *s = program.create<TCallStmt>();
    s->name = readIdent();
    s->typeArgs = readExprs();
    s->args = readExprs();
    s->throws = readCanThrow();
    return s;
  }
  case 8: {
    expectFields(tag, 3, "statement");
    auto *s = program.create<VarDeclsNoInitStmt>();
    s->names = readIdents();
    s->type = readType();
    return s;
  }
  case 9: {
    expectFields(tag, 3, "statement");
    auto *s = program.create<IfStmt>();
    s->branches = readList<ElsIfStmt>([&] {
      expectArray(next(), 3, "elsif");
      ElsIfStmt branch;
      branch.cond = readExpr();
      branch.body = readStmts();
      branch.loc = readLocation();
      return branch;
    });
    s->elseBlock = asBlock(next());
    return s;
  }
  case 10: {
    expectFields(tag, 5, "statement");
    auto *s = program.create<CaseStmt>();
    s->subject = readExpr();
    s->type = readOptionalType();
    s->alts = readList<Alt>([&] {
      Tag alt = asTag(next());
      if (alt.value != 0)
        badTag(alt, "alternative");
      expectFields(alt, 4, "alternative");
      Alt a;
      a.patterns = readPatterns();
      a.guard = readOptionalExpr();
      a.body = readStmts();
      a.loc = readLocation();
      return a;
    });
    s->otherwise = readOptionalBlock();
    return s;
  }
  case 11: {
    expectFields(tag, 7, "statement");
    auto *s = program.create<ForStmt>();
    s->var = readIdent();
    s->type = readType();
    s->start = readExpr();
    s->direction = readEnum<Direction>(2, "direction");
    s->stop = readExpr();
    s->body = readStmts();
    return s;
  }
  case 12: {
    expectFields(tag, 3, "statement");
    auto *s = program.create<WhileStmt>();
    s->cond = readExpr();
    s->body = readStmts();
    return s;
  }
  case 13: {
    expectFields(tag, 4, "statement");
    auto *s = program.create<RepeatStmt>();
    s->body = readStmts();
    s->cond = readExpr();
    s->condPos = readPosition();
    return s;
  }
  case 14: {
    expectFields(tag, 5, "statement");
    auto *s = program.create<TryStmt>();
    s->body = readStmts();
    s->catchPos = readPosition();
    s->catchers = readList<Catcher>([&] {
      Tag catcher = asTag(next());
      if (catcher.value != 0)
        badTag(catcher, "catcher");
      expectFields(catcher, 4, "catcher");
      Catcher c;
      c.name = readIdent();
      c.exceptionType = readIdent();
      c.body = readStmts();
      c.loc = readLocation();
      return c;
    });
    s->otherwise = readOptionalBlock();
    return s;
  }
  default:
    badTag(tag, "statement");
    return nullptr;
  }
}

FunctionType Reader::readFunctionType() {
  expectArray(next(), 8, "function type");
  FunctionType type;
  type.parameters = readList<TypeParameter>([&] {
    expectArray(next(), 2, "type parameter");
    TypeParameter param;
    param.name = readIdent();
    param.type = readOptionalType();
    return param;
  });
  type.args = readList<Parameter>([&] {
    expectArray(next(), 3, "parameter");
    Parameter param;
    param.name = readIdent();
    param.type = readType();
    param.defaultValue = readOptionalExpr();
    return param;
  });
  Object setter = next();
  if (!isNil(setter)) {
    expectArray(setter, 2, "setter argument");
    type.setterName = readIdent();
    type.setterType = readType();
  }
  type.returnType = readType();
  type.arraySyntax = readBool();
  type.isGetterSetter = readBool();
  type.throws = readCanThrow();
  type.isBuiltin = readBool();
  return type;
}

Decl *Reader::readDecl() {
  Decl *decl = readDeclDesc(asTag(next()));
  Location loc = readLocation();
  if (failed() || !decl)
    return nullptr;
  decl->loc = loc;
  return decl;
}

/// Reads the fields of a declaration before its location, which every
/// declaration has as its last field.
Decl *Reader::readDeclDesc(const Tag &tag) {
  if (failed())
    return nullptr;
  auto fields = [&]() {
    return readList<Field>([&] {
      expectArray(next(), 2, "field");
      Field field;
      field.name = readIdent();
      field.type = readType();
      return field;
    });
  };
  switch (tag.value) {
  case 0: {
    expectFields(tag, 2, "declaration");
    auto *d = program.create<BuiltinTypeDecl>();
    d->name = readIdent();
    return d;
  }
  case 1: {
    expectFields(tag, 2, "declaration");
    auto *d = program.create<ForwardDecl>();
    d->name = readIdent();
    return d;
  }
  case 2: {
    expectFields(tag, 4, "declaration");
    auto *d = program.create<RecordDecl>();
    d->name = readIdent();
    d->parameters = readIdents();
    d->fields = fields();
    return d;
  }
  case 3: {
    expectFields(tag, 3, "declaration");
    auto *d = program.create<ExceptionDecl>();
    d->name = readIdent();
    d->fields = fields();
    return d;
  }
  case 4: {
    expectFields(tag, 4, "declaration");
    auto *d = program.create<TypedefDecl>();
    d->name = readIdent();
    d->parameters = readIdents();
    d->type = readType();
    return d;
  }
  case 5: {
    expectFields(tag, 3, "declaration");
    auto *d = program.create<EnumDecl>();
    d->name = readIdent();
    d->labels = readIdents();
    return d;
  }
  case 6: {
    expectFields(tag, 3, "declaration");
    auto *d = program.create<VarDecl>();
    d->name = readIdent();
    d->type = readType();
    return d;
  }
  case 7: {
    expectFields(tag, 4, "declaration");
    auto *d = program.create<ConstDecl>();
    d->name = readIdent();
    d->type = readOptionalType();
    d->value = readExpr();
    return d;
  }
  case 8: {
    expectFields(tag, 3, "declaration");
    auto *d = program.create<FunTypeDecl>();
    d->name = readIdent();
    d->type = readFunctionType();
    return d;
  }
  case 9: {
    expectFields(tag, 4, "declaration");
    auto *d = program.create<FunDefnDecl>();
    d->name = readIdent();
    d->type = readFunctionType();
    d->body = readStmts();
    return d;
  }
  case 10: {
    expectFields(tag, 3, "declaration");
    auto *d = program.create<FunInstanceDecl>();
    d->name = readIdent();
    d->parameters = readList<InstanceParameter>([&] {
      expectArray(next(), 2, "instance parameter");
      InstanceParameter param;
      param.name = readIdent();
      Object value = next();
      if (!isNil(value)) {
        auto *v = program.create<Value>();
        *v = asValue(value);
        param.value = v;
      }
      return param;
    });
    return d;
  }
  case 11: {
    expectFields(tag, 5, "declaration");
    auto *d = program.create<FunFFIDecl>();
    d->foreignName = readString();
    d->isExport = readBool();
    d->name = readIdent();
    d->parameters = readList<FFIParameter>([&] {
      expectArray(next(), 2, "foreign parameter");
      FFIParameter param;
      param.name = readIdent();
      param.value = readValue();
      return param;
    });
    return d;
  }
  case 12: {
    expectFields(tag, 4, "declaration");
    auto *d = program.create<VarFFIDecl>();
    d->foreignName = readString();
    d->isExport = readBool();
    d->name = readIdent();
    return d;
  }
  case 13: {
    expectFields(tag, 4, "declaration");
    auto *d = program.create<TypeFFIDecl>();
    d->foreignName = readString();
    d->isExport = readBool();
    d->name = readIdent();
    return d;
  }
  case 14: {
    expectFields(tag, 3, "declaration");
    auto *d = program.create<Operator1Decl>();
    d->op = readEnum<Unop>(2, "unary operator");
    d->functions = readIdents();
    return d;
  }
  case 15: {
    expectFields(tag, 3, "declaration");
    auto *d = program.create<Operator2Decl>();
    d->op = readEnum<Binop>(27, "binary operator");
    d->functions = readIdents();
    return d;
  }
  case 16: {
    expectFields(tag, 4, "declaration");
    auto *d = program.create<ConfigDecl>();
    d->name = readIdent();
    d->type = readType();
    d->value = readExpr();
    return d;
  }
  case 17: {
    expectFields(tag, 3, "declaration");
    auto *d = program.create<UseDecl>();
    d->path = readIdent();
    d->alias = readIdent();
    return d;
  }
  default:
    badTag(tag, "declaration");
    return nullptr;
  }
}

llvm::Error Reader::run() {
  Object header = next();
  size_t headerLength = asArray(header);
  StringRef magic = headerLength >= 1 ? readString() : StringRef();
  int64_t version = headerLength >= 2 ? readInt() : 0;
  if (!failed() && magic != serializationMagic)
    fail("not a serialized ISA AST");
  if (!failed() && version != serializationVersion)
    fail("unsupported serialization version " + llvm::Twine(version) +
         ", expected " + llvm::Twine(serializationVersion));
  if (!failed() && headerLength != 2)
    fail("expected 2 elements in header, found " + llvm::Twine(headerLength));

  while (!failed()) {
    ++entry;
    Object object;
    llvm::Expected<bool> more = input.read(object);
    if (!more) {
      fail(llvm::toString(more.takeError()));
      break;
    }
    if (!*more)
      break;
    expectArray(object, 2, "entry");
    int64_t kind = readInt();
    if (failed())
      break;
    switch (kind) {
    case 0:
      program.addFile(readString());
      break;
    case 1:
      if (Ident *ident = readIdentEntry())
        program.addIdent(ident);
      break;
    case 2:
      if (Decl *decl = readDecl())
        program.addDecl(decl);
      break;
    default:
      fail("unknown entry kind " + llvm::Twine(kind));
    }
  }

  if (failed())
    return llvm::createStringError(llvm::inconvertibleErrorCode(),
                                   "entry " + llvm::Twine(entry) + ": " +
                                       error);
  return llvm::Error::success();
}

} // namespace

llvm::Expected<std::unique_ptr<Program>>
isakit::intel::readProgram(std::unique_ptr<llvm::MemoryBuffer> input) {
  auto program = std::make_unique<Program>(std::move(input));
  if (llvm::Error error = Reader(*program).run())
    return std::move(error);
  return std::move(program);
}

llvm::Expected<std::unique_ptr<Program>>
isakit::intel::readProgramFile(StringRef path) {
  llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>> buffer =
      llvm::MemoryBuffer::getFileOrSTDIN(path, false, false);
  if (std::error_code ec = buffer.getError())
    return llvm::createStringError(ec,
                                   "cannot read " + path + ": " + ec.message());
  return readProgram(std::move(*buffer));
}
