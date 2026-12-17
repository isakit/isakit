//===- Reader.cpp - Reader for serialized ASL ASTs ------------------------===//
//
// The format is described in SerializeBin.ml of the herdtools7 fork. The
// reader pulls one MessagePack object at a time and checks the tag and arity
// of every node. After the first error, every read yields nil so that the
// reader unwinds without further diagnostics. Nesting is limited so that
// malformed input cannot exhaust the stack of the reader or of later passes
// over the AST.
//
//===----------------------------------------------------------------------===//

#include "isakit/ASL/Reader.h"

#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/Twine.h"
#include "llvm/BinaryFormat/MsgPackReader.h"

#include <limits>

using namespace isakit::asl;
using llvm::ArrayRef;
using llvm::SmallVector;
using llvm::StringRef;
using llvm::msgpack::Object;
using MPType = llvm::msgpack::Type;

namespace {

/// The deepest nesting of expressions, l-expressions, statements, and
/// bitfields accepted. The full Arm specification nests less than 60 deep.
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

  /// Reads a quoted string of digits drawn from the allowed characters and
  /// returns it without the quotes.
  StringRef readQuotedDigits(StringRef allowed, StringRef what) {
    StringRef text = readString();
    if (failed())
      return {};
    if (text.size() < 2 || !text.starts_with("'") || !text.ends_with("'") ||
        text.drop_front().drop_back().find_first_not_of(allowed) !=
            StringRef::npos) {
      fail("malformed " + what + " " + text);
      return {};
    }
    return text.drop_front().drop_back();
  }

  StringRef asString(const Object &object) {
    if (object.Kind == MPType::String)
      return object.Raw;
    fail("expected a string");
    return {};
  }

  StringRef readString() { return asString(next()); }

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

  template <typename T, typename F> ArrayRef<T> readList(F readElement) {
    size_t length = asArray(next());
    SmallVector<T, 8> elements;
    for (size_t i = 0; i < length && !failed(); ++i)
      elements.push_back(readElement());
    if (failed())
      return {};
    return program.copy(ArrayRef<T>(elements));
  }

  ArrayRef<StringRef> readStrings() {
    return readList<StringRef>([&] { return readString(); });
  }

  std::optional<StringRef> readOptionalString() {
    Object object = next();
    if (object.Kind == MPType::Nil)
      return std::nullopt;
    return asString(object);
  }

  template <typename E> E readEnum(int64_t count, StringRef what) {
    int64_t value = readInt();
    if (value < 0 || value >= count) {
      fail("invalid " + what + " " + llvm::Twine(value));
      return E();
    }
    return static_cast<E>(value);
  }

  Location readLocation();
  const Type *asTypeRef(const Object &object);
  const Type *readTypeRef() { return asTypeRef(next()); }
  const Type *readOptionalTypeRef();

  Literal readLiteral();
  Call readCall();
  Slice readSlice();
  ArrayRef<Slice> readSlices() {
    return readList<Slice>([&] { return readSlice(); });
  }
  Pattern readPattern();

  Expr *readExpr() { return readExpr(next()); }
  Expr *readExpr(const Object &head);
  Expr *readExprDesc(const Tag &tag);
  Expr *readOptionalExpr();
  ArrayRef<Expr *> readExprs() {
    return readList<Expr *>([&] { return readExpr(); });
  }

  Type *readTypeDesc(const Tag &tag);
  IntConstraint readIntConstraint();
  BitField readBitField();
  ArrayRef<Field> readFields();

  LExpr *readLExpr();
  LExpr *readLExprDesc(const Tag &tag);
  ArrayRef<BitRange> readBitRanges();

  Stmt *readStmt() { return readStmt(next()); }
  Stmt *readStmt(const Object &head);
  Stmt *readStmtDesc(const Tag &tag);
  Stmt *readOptionalStmt();

  Decl *readDecl();
  Decl *readDeclDesc(const Tag &tag);
};

Location Reader::readLocation() {
  Object object = next();
  Location loc;
  if (object.Kind == MPType::Nil)
    return loc;
  expectArray(object, 5, "location");
  int64_t file = readInt();
  loc.startLine = readInt32("line");
  loc.startCol = readInt32("column");
  loc.endLine = readInt32("line");
  loc.endCol = readInt32("column");
  if (failed())
    return Location();
  if (file < 0 || static_cast<size_t>(file) >= program.getFiles().size()) {
    fail("undefined file index " + llvm::Twine(file));
    return Location();
  }
  // aslref marks synthesized nodes with an empty file name at line zero.
  if (program.getFiles()[file].empty() && loc.startLine == 0)
    return Location();
  loc.file = static_cast<uint32_t>(file);
  return loc;
}

const Type *Reader::asTypeRef(const Object &object) {
  int64_t index = asInt(object);
  if (failed())
    return nullptr;
  if (index < 0 || static_cast<size_t>(index) >= program.getTypes().size()) {
    fail("undefined type index " + llvm::Twine(index));
    return nullptr;
  }
  return program.getTypes()[index];
}

const Type *Reader::readOptionalTypeRef() {
  Object object = next();
  if (object.Kind == MPType::Nil)
    return nullptr;
  return asTypeRef(object);
}

/// Returns whether the text is a decimal integer with an optional sign.
static bool isInteger(StringRef text) {
  text.consume_front("-");
  return !text.empty() && llvm::all_of(text, llvm::isDigit);
}

Literal Reader::readLiteral() {
  Tag tag = asTag(next());
  expectFields(tag, 1, "literal");
  Literal literal;
  switch (tag.value) {
  case 1:
    literal.kind = Literal::Kind::Bool;
    literal.boolValue = readBool();
    return literal;
  case 0:
    literal.kind = Literal::Kind::Int;
    literal.text = readString();
    if (!failed() && !isInteger(literal.text))
      fail("malformed integer literal " + literal.text);
    return literal;
  case 2: {
    literal.kind = Literal::Kind::Real;
    literal.text = readString();
    auto [num, den] = literal.text.split('/');
    if (!failed() && (!isInteger(num) || (literal.text.contains('/') &&
                                          !llvm::all_of(den, llvm::isDigit))))
      fail("malformed real literal " + literal.text);
    return literal;
  }
  case 3:
    literal.kind = Literal::Kind::BitVector;
    literal.text = readQuotedDigits("01", "bitvector literal");
    return literal;
  case 4:
  case 5:
    literal.kind = static_cast<Literal::Kind>(tag.value);
    literal.text = readString();
    return literal;
  default:
    badTag(tag, "literal");
    return literal;
  }
}

Call Reader::readCall() {
  expectArray(next(), 4, "call");
  Call call;
  call.name = readString();
  call.params = readExprs();
  call.args = readExprs();
  call.callType = readEnum<SubprogramType>(4, "subprogram type");
  return call;
}

Slice Reader::readSlice() {
  Tag tag = asTag(next());
  Slice slice;
  if (tag.value < 0 || tag.value > 3) {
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
  expectArray(next(), 2, "pattern");
  Pattern pattern;
  pattern.loc = readLocation();
  Tag tag = asTag(next());
  switch (tag.value) {
  case 0:
    pattern.kind = Pattern::Kind::All;
    expectFields(tag, 0, "pattern");
    break;
  case 1:
  case 2:
  case 5:
    pattern.kind = static_cast<Pattern::Kind>(tag.value);
    expectFields(tag, 1, "pattern");
    pattern.first = readExpr();
    break;
  case 3:
    pattern.kind = Pattern::Kind::Mask;
    expectFields(tag, 1, "pattern");
    pattern.mask = readQuotedDigits("01x", "mask");
    break;
  case 4:
    pattern.kind = Pattern::Kind::Range;
    expectFields(tag, 2, "pattern");
    pattern.first = readExpr();
    pattern.second = readExpr();
    break;
  default:
    badTag(tag, "pattern");
  }
  return pattern;
}

Expr *Reader::readExpr(const Object &head) {
  DepthGuard guard(*this);
  expectArray(head, 3, "expression");
  Location loc = readLocation();
  Expr *expr = readExprDesc(asTag(next()));
  const Type *type = readOptionalTypeRef();
  if (failed() || !expr)
    return nullptr;
  expr->loc = loc;
  expr->type = type;
  return expr;
}

Expr *Reader::readOptionalExpr() {
  Object object = next();
  if (object.Kind == MPType::Nil)
    return nullptr;
  return readExpr(object);
}

Expr *Reader::readExprDesc(const Tag &tag) {
  if (failed())
    return nullptr;
  switch (tag.value) {
  case 0: {
    expectFields(tag, 1, "expression");
    auto *e = program.create<LiteralExpr>();
    e->value = readLiteral();
    return e;
  }
  case 1: {
    expectFields(tag, 1, "expression");
    auto *e = program.create<VarExpr>();
    e->name = readString();
    return e;
  }
  case 2: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<ATCExpr>();
    e->operand = readExpr();
    e->target = readTypeRef();
    return e;
  }
  case 3: {
    expectFields(tag, 3, "expression");
    auto *e = program.create<BinopExpr>();
    e->op = readEnum<Binop>(26, "binary operator");
    e->lhs = readExpr();
    e->rhs = readExpr();
    return e;
  }
  case 4: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<UnopExpr>();
    e->op = readEnum<Unop>(3, "unary operator");
    e->operand = readExpr();
    return e;
  }
  case 5: {
    expectFields(tag, 1, "expression");
    auto *e = program.create<CallExpr>();
    e->call = readCall();
    return e;
  }
  case 6: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<SliceExpr>();
    e->base = readExpr();
    e->slices = readSlices();
    return e;
  }
  case 7: {
    expectFields(tag, 3, "expression");
    auto *e = program.create<CondExpr>();
    e->cond = readExpr();
    e->thenExpr = readExpr();
    e->elseExpr = readExpr();
    return e;
  }
  case 8: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<GetArrayExpr>();
    e->base = readExpr();
    e->index = readExpr();
    return e;
  }
  case 9: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<GetFieldExpr>();
    e->base = readExpr();
    e->field = readString();
    return e;
  }
  case 10: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<GetFieldsExpr>();
    e->base = readExpr();
    e->fields = readStrings();
    return e;
  }
  case 11: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<GetCollectionFieldsExpr>();
    e->collection = readString();
    e->fields = readStrings();
    return e;
  }
  case 12: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<GetItemExpr>();
    e->base = readExpr();
    e->index = readInt();
    return e;
  }
  case 13: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<RecordExpr>();
    e->recordType = readTypeRef();
    e->fields = readList<FieldInit>([&] {
      expectArray(next(), 2, "field initializer");
      FieldInit init;
      init.name = readString();
      init.value = readExpr();
      return init;
    });
    return e;
  }
  case 14: {
    expectFields(tag, 1, "expression");
    auto *e = program.create<TupleExpr>();
    e->elements = readExprs();
    return e;
  }
  case 15: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<ArrayExpr>();
    e->length = readExpr();
    e->value = readExpr();
    return e;
  }
  case 16: {
    expectFields(tag, 1, "expression");
    auto *e = program.create<ArbitraryExpr>();
    e->valueType = readTypeRef();
    return e;
  }
  case 17: {
    expectFields(tag, 2, "expression");
    auto *e = program.create<PatternExpr>();
    e->subject = readExpr();
    expectArray(next(), 2, "pattern matcher");
    e->patterns = readList<Pattern>([&] { return readPattern(); });
    e->negative = readEnum<int64_t>(2, "pattern kind") == 1;
    return e;
  }
  default:
    badTag(tag, "expression");
    return nullptr;
  }
}

IntConstraint Reader::readIntConstraint() {
  Tag tag = asTag(next());
  IntConstraint constraint;
  if (tag.value == 0) {
    expectFields(tag, 1, "integer constraint");
    constraint.low = readExpr();
  } else if (tag.value == 1) {
    expectFields(tag, 2, "integer constraint");
    constraint.isRange = true;
    constraint.low = readExpr();
    constraint.high = readExpr();
  } else {
    badTag(tag, "integer constraint");
  }
  return constraint;
}

BitField Reader::readBitField() {
  DepthGuard guard(*this);
  Tag tag = asTag(next());
  BitField field;
  if (tag.value < 0 || tag.value > 2) {
    badTag(tag, "bitfield");
    return field;
  }
  field.kind = static_cast<BitField::Kind>(tag.value);
  expectFields(tag, field.kind == BitField::Kind::Simple ? 2 : 3, "bitfield");
  field.name = readString();
  field.slices = readSlices();
  if (field.kind == BitField::Kind::Nested)
    field.nested = readList<BitField>([&] { return readBitField(); });
  else if (field.kind == BitField::Kind::Typed)
    field.type = readTypeRef();
  return field;
}

ArrayRef<Field> Reader::readFields() {
  return readList<Field>([&] {
    expectArray(next(), 2, "field");
    Field field;
    field.name = readString();
    field.type = readTypeRef();
    return field;
  });
}

Type *Reader::readTypeDesc(const Tag &tag) {
  if (failed())
    return nullptr;
  switch (tag.value) {
  case 0: {
    expectFields(tag, 1, "type");
    auto *t = program.create<IntType>();
    Tag constraint = asTag(next());
    switch (constraint.value) {
    case 0:
      expectFields(constraint, 0, "constraint kind");
      t->constraintKind = IntType::ConstraintKind::Unconstrained;
      break;
    case 1: {
      expectFields(constraint, 2, "constraint kind");
      t->constraintKind = IntType::ConstraintKind::WellConstrained;
      t->constraints =
          readList<IntConstraint>([&] { return readIntConstraint(); });
      Tag precision = asTag(next());
      expectFields(precision, 0, "precision loss");
      if (precision.value != 0 && precision.value != 1)
        badTag(precision, "precision loss");
      t->precisionLost = precision.value == 1;
      break;
    }
    case 2:
      expectFields(constraint, 0, "constraint kind");
      t->constraintKind = IntType::ConstraintKind::Pending;
      break;
    case 3:
      expectFields(constraint, 1, "constraint kind");
      t->constraintKind = IntType::ConstraintKind::Parameterized;
      t->parameter = readString();
      break;
    default:
      badTag(constraint, "constraint kind");
    }
    return t;
  }
  case 1: {
    expectFields(tag, 2, "type");
    auto *t = program.create<BitsType>();
    t->width = readExpr();
    t->bitfields = readList<BitField>([&] { return readBitField(); });
    return t;
  }
  case 2:
  case 3:
  case 4:
    expectFields(tag, 0, "type");
    return program.create<Type>(static_cast<Type::Kind>(tag.value));
  case 5: {
    expectFields(tag, 1, "type");
    auto *t = program.create<EnumType>();
    t->labels = readStrings();
    return t;
  }
  case 6: {
    expectFields(tag, 1, "type");
    auto *t = program.create<TupleType>();
    t->elements = readList<const Type *>([&] { return readTypeRef(); });
    return t;
  }
  case 7: {
    expectFields(tag, 2, "type");
    auto *t = program.create<ArrayType>();
    t->length = readExpr();
    t->element = readTypeRef();
    return t;
  }
  case 8:
  case 9:
  case 10: {
    expectFields(tag, 1, "type");
    auto *t =
        program.create<StructuredType>(static_cast<Type::Kind>(tag.value));
    t->fields = readFields();
    return t;
  }
  case 11: {
    expectFields(tag, 1, "type");
    auto *t = program.create<NamedType>();
    t->name = readString();
    return t;
  }
  default:
    badTag(tag, "type");
    return nullptr;
  }
}

ArrayRef<BitRange> Reader::readBitRanges() {
  return readList<BitRange>([&] {
    expectArray(next(), 2, "bit range");
    int64_t low = readInt();
    int64_t width = readInt();
    return BitRange(low, width);
  });
}

LExpr *Reader::readLExpr() {
  DepthGuard guard(*this);
  expectArray(next(), 3, "l-expression");
  Location loc = readLocation();
  LExpr *lexpr = readLExprDesc(asTag(next()));
  const Type *type = readOptionalTypeRef();
  if (failed() || !lexpr)
    return nullptr;
  lexpr->loc = loc;
  lexpr->type = type;
  return lexpr;
}

LExpr *Reader::readLExprDesc(const Tag &tag) {
  if (failed())
    return nullptr;
  switch (tag.value) {
  case 0:
    expectFields(tag, 0, "l-expression");
    return program.create<DiscardLExpr>();
  case 1: {
    expectFields(tag, 1, "l-expression");
    auto *e = program.create<VarLExpr>();
    e->name = readString();
    return e;
  }
  case 2: {
    expectFields(tag, 2, "l-expression");
    auto *e = program.create<SliceLExpr>();
    e->base = readLExpr();
    e->slices = readSlices();
    return e;
  }
  case 3: {
    expectFields(tag, 2, "l-expression");
    auto *e = program.create<SetArrayLExpr>();
    e->base = readLExpr();
    e->index = readExpr();
    return e;
  }
  case 4: {
    expectFields(tag, 2, "l-expression");
    auto *e = program.create<SetFieldLExpr>();
    e->base = readLExpr();
    e->field = readString();
    return e;
  }
  case 5: {
    expectFields(tag, 3, "l-expression");
    auto *e = program.create<SetFieldsLExpr>();
    e->base = readLExpr();
    e->fields = readStrings();
    e->ranges = readBitRanges();
    return e;
  }
  case 6: {
    expectFields(tag, 3, "l-expression");
    auto *e = program.create<SetCollectionFieldsLExpr>();
    e->collection = readString();
    e->fields = readStrings();
    e->ranges = readBitRanges();
    return e;
  }
  case 7: {
    expectFields(tag, 1, "l-expression");
    auto *e = program.create<DestructuringLExpr>();
    e->elements = readList<LExpr *>([&] { return readLExpr(); });
    return e;
  }
  default:
    badTag(tag, "l-expression");
    return nullptr;
  }
}

Stmt *Reader::readStmt(const Object &head) {
  DepthGuard guard(*this);
  expectArray(head, 2, "statement");
  Location loc = readLocation();
  Stmt *stmt = readStmtDesc(asTag(next()));
  if (failed() || !stmt)
    return nullptr;
  stmt->loc = loc;
  return stmt;
}

Stmt *Reader::readOptionalStmt() {
  Object object = next();
  if (object.Kind == MPType::Nil)
    return nullptr;
  return readStmt(object);
}

Stmt *Reader::readStmtDesc(const Tag &tag) {
  if (failed())
    return nullptr;
  switch (tag.value) {
  case 0:
    expectFields(tag, 0, "statement");
    return program.create<PassStmt>();
  case 1: {
    expectFields(tag, 1, "statement");
    auto *s = program.create<SeqStmt>();
    s->stmts = readList<Stmt *>([&] { return readStmt(); });
    if (!failed() && s->stmts.size() < 2)
      fail("sequence with fewer than two statements");
    return s;
  }
  case 2: {
    expectFields(tag, 4, "statement");
    auto *s = program.create<DeclStmt>();
    s->isLet = readEnum<int64_t>(2, "declaration keyword") == 1;
    Tag item = asTag(next());
    expectFields(item, 1, "declaration item");
    if (item.value == 0) {
      StringRef name = readString();
      s->names = program.copy(ArrayRef<StringRef>(name));
    } else if (item.value == 1) {
      s->isTuple = true;
      s->names = readStrings();
    } else {
      badTag(item, "declaration item");
    }
    s->declType = readOptionalTypeRef();
    s->init = readOptionalExpr();
    return s;
  }
  case 3: {
    expectFields(tag, 2, "statement");
    auto *s = program.create<AssignStmt>();
    s->lhs = readLExpr();
    s->rhs = readExpr();
    return s;
  }
  case 4: {
    expectFields(tag, 1, "statement");
    auto *s = program.create<CallStmt>();
    s->call = readCall();
    return s;
  }
  case 5: {
    expectFields(tag, 1, "statement");
    auto *s = program.create<ReturnStmt>();
    s->value = readOptionalExpr();
    return s;
  }
  case 6: {
    expectFields(tag, 2, "statement");
    auto *s = program.create<CondStmt>();
    s->branches = readList<CondBranch>([&] {
      expectArray(next(), 2, "conditional branch");
      CondBranch branch;
      branch.cond = readExpr();
      branch.body = readStmt();
      return branch;
    });
    s->elseStmt = readStmt();
    if (!failed() && s->branches.empty())
      fail("conditional without branches");
    return s;
  }
  case 7: {
    expectFields(tag, 1, "statement");
    auto *s = program.create<AssertStmt>();
    s->cond = readExpr();
    return s;
  }
  case 8: {
    expectFields(tag, 6, "statement");
    auto *s = program.create<ForStmt>();
    s->indexName = readString();
    s->start = readExpr();
    s->down = readEnum<int64_t>(2, "loop direction") == 1;
    s->end = readExpr();
    s->body = readStmt();
    s->limit = readOptionalExpr();
    return s;
  }
  case 9: {
    expectFields(tag, 3, "statement");
    auto *s = program.create<WhileStmt>();
    s->cond = readExpr();
    s->limit = readOptionalExpr();
    s->body = readStmt();
    return s;
  }
  case 10: {
    expectFields(tag, 3, "statement");
    auto *s = program.create<RepeatStmt>();
    s->body = readStmt();
    s->cond = readExpr();
    s->limit = readOptionalExpr();
    return s;
  }
  case 11: {
    expectFields(tag, 2, "statement");
    auto *s = program.create<ThrowStmt>();
    s->value = readExpr();
    s->exceptionType = readOptionalString();
    return s;
  }
  case 12: {
    expectFields(tag, 3, "statement");
    auto *s = program.create<TryStmt>();
    s->body = readStmt();
    s->catchers = readList<Catcher>([&] {
      expectArray(next(), 3, "catcher");
      Catcher catcher;
      catcher.name = readOptionalString();
      catcher.exceptionType = readString();
      catcher.body = readStmt();
      return catcher;
    });
    s->otherwise = readOptionalStmt();
    return s;
  }
  case 13: {
    expectFields(tag, 3, "statement");
    auto *s = program.create<PrintStmt>();
    s->args = readExprs();
    s->newline = readBool();
    s->debug = readBool();
    return s;
  }
  case 14:
    expectFields(tag, 0, "statement");
    return program.create<UnreachableStmt>();
  case 15: {
    expectFields(tag, 2, "statement");
    auto *s = program.create<PragmaStmt>();
    s->name = readString();
    s->args = readExprs();
    return s;
  }
  default:
    badTag(tag, "statement");
    return nullptr;
  }
}

Decl *Reader::readDecl() {
  expectArray(next(), 2, "declaration");
  Location loc = readLocation();
  Decl *decl = readDeclDesc(asTag(next()));
  if (failed() || !decl)
    return nullptr;
  decl->loc = loc;
  return decl;
}

Decl *Reader::readDeclDesc(const Tag &tag) {
  if (failed())
    return nullptr;
  switch (tag.value) {
  case 0: {
    expectFields(tag, 10, "declaration");
    auto *d = program.create<FuncDecl>();
    d->name = readString();
    d->parameters = readList<Parameter>([&] {
      expectArray(next(), 2, "parameter");
      Parameter param;
      param.name = readString();
      param.type = readOptionalTypeRef();
      return param;
    });
    d->args = readList<Parameter>([&] {
      expectArray(next(), 2, "argument");
      Parameter arg;
      arg.name = readString();
      arg.type = readTypeRef();
      return arg;
    });
    Tag body = asTag(next());
    expectFields(body, 1, "subprogram body");
    if (body.value == 0)
      d->body = readStmt();
    else if (body.value == 1)
      d->primitiveSideEffects = readBool();
    else
      badTag(body, "subprogram body");
    d->returnType = readOptionalTypeRef();
    d->subprogramType = readEnum<SubprogramType>(4, "subprogram type");
    d->recurseLimit = readOptionalExpr();
    Object qualifier = next();
    if (qualifier.Kind != MPType::Nil) {
      int64_t value = asInt(qualifier);
      if (value < 0 || value > 2)
        fail("invalid function qualifier " + llvm::Twine(value));
      d->qualifier = static_cast<FuncQualifier>(value);
    }
    Object override = next();
    if (override.Kind != MPType::Nil) {
      int64_t value = asInt(override);
      if (value < 0 || value > 1)
        fail("invalid override " + llvm::Twine(value));
      d->override = static_cast<Override>(value);
    }
    d->builtin = readBool();
    return d;
  }
  case 1: {
    expectFields(tag, 4, "declaration");
    auto *d = program.create<GlobalStorageDecl>();
    d->keyword = readEnum<GlobalStorageDecl::Keyword>(4, "storage keyword");
    d->name = readString();
    d->declType = readOptionalTypeRef();
    d->init = readOptionalExpr();
    if (!failed() && !d->declType && !d->init)
      fail("global storage without type or initial value");
    return d;
  }
  case 2: {
    expectFields(tag, 2, "declaration");
    auto *d = program.create<TypeDecl>();
    d->name = readString();
    d->declType = readTypeRef();
    return d;
  }
  case 3: {
    expectFields(tag, 2, "declaration");
    auto *d = program.create<PragmaDecl>();
    d->name = readString();
    d->args = readExprs();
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
  if (!failed() && magic != "aslref-ast")
    fail("not a serialized aslref AST");
  if (!failed() && version != serializationVersion)
    fail("unsupported serialization version " + llvm::Twine(version) +
         ", expected " + llvm::Twine(serializationVersion));
  if (!failed() && headerLength != 3)
    fail("expected 3 elements in header, found " + llvm::Twine(headerLength));
  StringRef revision = readString();
  if (revision == "EAC1")
    program.setRevision(Revision::EAC1);
  else if (revision == "EAC2")
    program.setRevision(Revision::EAC2);
  else if (revision == "DEV")
    program.setRevision(Revision::Dev);
  else if (!failed())
    fail("unknown language revision " + revision);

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
      if (Type *type = readTypeDesc(asTag(next())))
        program.addType(type);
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
isakit::asl::readProgram(std::unique_ptr<llvm::MemoryBuffer> input) {
  auto program = std::make_unique<Program>(std::move(input));
  if (llvm::Error error = Reader(*program).run())
    return std::move(error);
  return std::move(program);
}

llvm::Expected<std::unique_ptr<Program>>
isakit::asl::readProgramFile(StringRef path) {
  llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>> buffer =
      llvm::MemoryBuffer::getFileOrSTDIN(path, false, false);
  if (std::error_code ec = buffer.getError())
    return llvm::createStringError(ec,
                                   "cannot read " + path + ": " + ec.message());
  return readProgram(std::move(*buffer));
}
