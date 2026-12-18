//===- Reader.cpp - Reader for serialized Sail ASTs -----------------------===//
//
// The format is described in sail-plugin/encode.ml. The reader pulls one
// MessagePack object at a time and checks the tag and arity of every node.
// After the first error, every read yields nil so that the reader unwinds
// without further diagnostics. A chain of matches is rebuilt into nested
// matches. Nesting is limited so that malformed input cannot exhaust the stack
// of the reader or of later passes over the AST. The limit counts the matches
// of a chain as they will be nested, and the height of every type reached
// through the type table.
//
//===----------------------------------------------------------------------===//

#include "isakit/Sail/Reader.h"

#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/Twine.h"
#include "llvm/BinaryFormat/MsgPackReader.h"

#include <limits>

using namespace isakit::sail;
using llvm::ArrayRef;
using llvm::SmallVector;
using llvm::StringRef;
using llvm::msgpack::Object;
using MPType = llvm::msgpack::Type;

namespace {

/// The deepest nesting of nodes accepted. The RISC-V model nests about 400
/// deep, in the chain of matches of its decode function.
constexpr unsigned maxDepth = 1000;

/// The range of integers that the serialization writes as MessagePack
/// integers, those of a 63-bit OCaml int.
constexpr int64_t minSmall = -(int64_t(1) << 62);
constexpr int64_t maxSmall = (int64_t(1) << 62) - 1;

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
  /// The deepest nesting reached while reading the current type entry.
  unsigned peakDepth = 0;
  /// The height of each type of the type table, counting the type itself.
  std::vector<unsigned> typeHeights;

  /// Tracks the nesting depth for the lifetime of a node being read.
  class DepthGuard {
  public:
    explicit DepthGuard(Reader &reader) : reader(reader) {
      reader.enter(reader.depth + 1);
      ++reader.depth;
    }
    ~DepthGuard() { --reader.depth; }

  private:
    Reader &reader;
  };

  bool failed() const { return !error.empty(); }

  /// Records that the nesting reaches the given depth.
  void enter(unsigned reach) {
    if (reach > maxDepth)
      fail("nesting deeper than " + llvm::Twine(maxDepth));
    peakDepth = std::max(peakDepth, reach);
  }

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

  StringRef asString(const Object &object) {
    if (object.Kind == MPType::String)
      return object.Raw;
    fail("expected a string");
    return {};
  }

  StringRef readString() { return asString(next()); }

  bool asBool(const Object &object) {
    if (object.Kind == MPType::Boolean)
      return object.Bool;
    fail("expected a boolean");
    return false;
  }

  bool readBool() { return asBool(next()); }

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

  void expectArray(size_t length, StringRef what) {
    expectArray(next(), length, what);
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
    if (length == 1) {
      fail("expected a constant constructor as an integer");
      return {};
    }
    return {readInt(), length - 1};
  }

  Tag readTag() { return asTag(next()); }

  /// Checks the number of fields of a tag and returns whether reading may
  /// continue.
  bool expectFields(const Tag &tag, size_t fields, StringRef what) {
    if (!failed() && tag.fields != fields)
      fail("expected " + llvm::Twine(fields) + " fields in " + what + " " +
           llvm::Twine(tag.value) + ", found " + llvm::Twine(tag.fields));
    return !failed();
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

  /// Reads a list or nil, which stands for the empty list.
  template <typename T, typename F> ArrayRef<T> readOptionalList(F element) {
    Object object = next();
    if (object.Kind == MPType::Nil)
      return {};
    size_t length = asArray(object);
    SmallVector<T, 8> elements;
    for (size_t i = 0; i < length && !failed(); ++i)
      elements.push_back(element());
    if (failed())
      return {};
    if (elements.empty())
      fail("expected nil for an empty list");
    return program.copy(ArrayRef<T>(elements));
  }

  ArrayRef<StringRef> readStrings() {
    return readList<StringRef>([&] { return readString(); });
  }

  template <typename E> E readEnum(int64_t count, StringRef what) {
    int64_t value = readInt();
    if (!failed() && (value < 0 || value >= count)) {
      fail("invalid " + what + " " + llvm::Twine(value));
      return E();
    }
    return static_cast<E>(value);
  }

  Integer readInteger();
  Id asId(const Object &object);
  Id readId() { return asId(next()); }
  ArrayRef<Id> readIds() {
    return readList<Id>([&] { return readId(); });
  }
  StringRef readKid() { return readString(); }
  KindedId readKindedId();

  Location readLocation();
  const AttrData *readAttrData() { return readAttrData(next()); }
  const AttrData *readAttrData(const Object &head);
  ArrayRef<AttrField> readAttrFields();
  ArrayRef<Attribute> readAttrs();
  ArrayRef<TypeBinding> readInst();
  Annotation readAnnotation();
  Annotation readAnnotationTail(Location loc);
  DefAnnot readDefAnnot();

  const Type *asTypeRef(const Object &object);
  const Type *readTypeRef() { return asTypeRef(next()); }
  ArrayRef<const Type *> readTypeRefs() {
    return readList<const Type *>([&] { return readTypeRef(); });
  }
  Type *readTypeDesc(const Tag &tag);
  const TypeArg *readTypeArg();
  ArrayRef<const TypeArg *> readTypeArgs() {
    return readList<const TypeArg *>([&] { return readTypeArg(); });
  }
  const Nexp *readNexp();
  ArrayRef<const Nexp *> readNexps() {
    return readList<const Nexp *>([&] { return readNexp(); });
  }
  const Constraint *readConstraint();
  ArrayRef<QuantItem> readQuant();
  TypeScheme readTypeScheme();
  const TypeScheme *readTypeAnnot();

  Lit readLit();
  const Value *readValue();
  ArrayRef<const Value *> readValues() {
    return readList<const Value *>([&] { return readValue(); });
  }
  const TypPat *readTypPat();
  void readStructName(bool &hasName, Id &name);

  Pat *readPat(bool mapping);
  Pat *readPatDesc(const Tag &tag);
  Pat *readMPatDesc(const Tag &tag);
  ArrayRef<Pat *> readPats(bool mapping) {
    return readList<Pat *>([&] { return readPat(mapping); });
  }
  ArrayRef<FieldPat> readFieldPats(bool mapping);

  Exp *readExp() { return readExp(next()); }
  Exp *readExp(const Object &head);
  Exp *readExpDesc(const Tag &tag);
  Exp *readOptionalExp();
  ArrayRef<Exp *> readExps() {
    return readList<Exp *>([&] { return readExp(); });
  }
  Exp *readMatchChain();
  ArrayRef<PExp *> readArms(bool lastWithoutBody);
  PExp *readPExp(bool withoutBody);
  ArrayRef<FExp *> readFExps();

  LExp *readLExp();
  LExp *readLExpDesc(const Tag &tag);
  ArrayRef<LExp *> readLExps() {
    return readList<LExp *>([&] { return readLExp(); });
  }

  MPExp *readMPExp();
  Funcl *readFuncl();
  Mapcl *readMapcl();
  RecOpt readRecOpt();
  FunDef *readFunDef();
  TypeUnion readTypeUnion();
  RecordField readRecordField();
  ArrayRef<RecordField> readRecordFields() {
    return readList<RecordField>([&] { return readRecordField(); });
  }
  const IndexRange *readIndexRange();
  TypeDef *readTypeDef();
  ValSpec *readValSpec();
  Scattered *readScattered();
  Subst readSubst();

  Def *readDef();
  Def *readDefDesc(const Tag &tag);
};

/// Returns whether the text is a decimal integer with an optional sign.
static bool isInteger(StringRef text) {
  text.consume_front("-");
  return !text.empty() && llvm::all_of(text, llvm::isDigit);
}

Integer Reader::readInteger() {
  Object object = next();
  Integer result;
  if (object.Kind == MPType::String) {
    StringRef text = object.Raw;
    int64_t value;
    if (!isInteger(text) ||
        text.drop_front(text.starts_with("-")).starts_with("0"))
      fail("malformed integer " + text);
    else if (!text.getAsInteger(10, value) && value >= minSmall &&
             value <= maxSmall)
      fail("integer " + text + " written as a string");
    result.big = text;
    return result;
  }
  result.value = asInt(object);
  if (!failed() && (result.value < minSmall || result.value > maxSmall))
    fail("integer " + llvm::Twine(result.value) + " out of range");
  return result;
}

Id Reader::asId(const Object &object) {
  Id id;
  if (object.Kind == MPType::String) {
    id.name = object.Raw;
    return id;
  }
  if (object.Kind == MPType::Array) {
    expectArray(object, 1, "operator");
    id.kind = Id::Kind::Operator;
    id.name = readString();
    return id;
  }
  int64_t value = asInt(object);
  if (failed())
    return id;
  if (value == 0)
    id.kind = Id::Kind::AndBool;
  else if (value == 1)
    id.kind = Id::Kind::OrBool;
  else
    fail("invalid identifier " + llvm::Twine(value));
  return id;
}

KindedId Reader::readKindedId() {
  expectArray(2, "kinded identifier");
  KindedId var;
  var.kind = readEnum<VarKind>(3, "kind");
  var.kid = readKid();
  return var;
}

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
  if (!failed() && (loc.startLine < 0 || loc.startCol < 0 || loc.endLine < 0 ||
                    loc.endCol < 0))
    fail("negative position");
  if (failed())
    return Location();
  if (file < 0 || static_cast<size_t>(file) >= program.getFiles().size()) {
    fail("undefined file index " + llvm::Twine(file));
    return Location();
  }
  loc.file = static_cast<uint32_t>(file);
  return loc;
}

const AttrData *Reader::readAttrData(const Object &head) {
  DepthGuard guard(*this);
  Tag tag = asTag(head);
  if (!expectFields(tag, 1, "attribute data"))
    return nullptr;
  auto *data = program.create<AttrData>();
  switch (tag.value) {
  case 0:
    data->kind = AttrData::Kind::Object;
    data->fields = readAttrFields();
    break;
  case 1:
    data->kind = AttrData::Kind::List;
    data->elements = readList<const AttrData *>([&] { return readAttrData(); });
    break;
  case 2:
    data->kind = AttrData::Kind::Num;
    data->num = readInteger();
    break;
  case 3:
    data->kind = AttrData::Kind::String;
    data->string = readString();
    break;
  case 4:
    data->kind = AttrData::Kind::Bool;
    data->boolean = readBool();
    break;
  default:
    badTag(tag, "attribute data");
  }
  return data;
}

ArrayRef<AttrField> Reader::readAttrFields() {
  return readList<AttrField>([&] {
    expectArray(2, "attribute field");
    AttrField field;
    field.key = readString();
    field.value = readAttrData();
    return field;
  });
}

ArrayRef<Attribute> Reader::readAttrs() {
  return readOptionalList<Attribute>([&] {
    expectArray(2, "attribute");
    Attribute attr;
    attr.name = readString();
    Object data = next();
    if (data.Kind != MPType::Nil)
      attr.data = readAttrData(data);
    return attr;
  });
}

ArrayRef<TypeBinding> Reader::readInst() {
  return readOptionalList<TypeBinding>([&] {
    expectArray(2, "type binding");
    TypeBinding binding;
    binding.kid = readKid();
    binding.type = readTypeRef();
    return binding;
  });
}

Annotation Reader::readAnnotation() {
  expectArray(4, "annotation");
  return readAnnotationTail(readLocation());
}

/// Reads the type, attributes, and instantiation of an annotation.
Annotation Reader::readAnnotationTail(Location loc) {
  Annotation annot;
  annot.loc = loc;
  Object type = next();
  if (type.Kind != MPType::Nil)
    annot.type = asTypeRef(type);
  annot.attrs = readAttrs();
  annot.inst = readInst();
  return annot;
}

DefAnnot Reader::readDefAnnot() {
  expectArray(4, "definition annotation");
  DefAnnot annot;
  annot.loc = readLocation();
  Object doc = next();
  if (doc.Kind != MPType::Nil) {
    expectArray(doc, 2, "doc comment");
    annot.hasDoc = true;
    annot.doc.contents = readString();
    int64_t kind = readInt();
    if (!failed() && kind != 0 && kind != 1)
      fail("invalid comment kind " + llvm::Twine(kind));
    annot.doc.isLine = kind == 1;
  }
  annot.attrs = readAttrs();
  annot.isPrivate = readBool();
  return annot;
}

const Type *Reader::asTypeRef(const Object &object) {
  int64_t index = asInt(object);
  if (failed())
    return nullptr;
  if (index < 0 || static_cast<size_t>(index) >= program.getTypes().size()) {
    fail("undefined type index " + llvm::Twine(index));
    return nullptr;
  }
  enter(depth + typeHeights[index]);
  return program.getTypes()[index];
}

Type *Reader::readTypeDesc(const Tag &tag) {
  auto *type = program.create<Type>();
  switch (tag.value) {
  case 0:
    expectFields(tag, 0, "type");
    type->kind = Type::Kind::InternalUnknown;
    break;
  case 1:
    expectFields(tag, 1, "type");
    type->kind = Type::Kind::Id;
    type->id = readId();
    break;
  case 2:
    expectFields(tag, 1, "type");
    type->kind = Type::Kind::Var;
    type->kid = readKid();
    break;
  case 3:
    expectFields(tag, 2, "type");
    type->kind = Type::Kind::Fn;
    type->types = readTypeRefs();
    type->result = readTypeRef();
    break;
  case 4: {
    expectFields(tag, 2, "type");
    type->kind = Type::Kind::Bidir;
    const Type *sides[] = {readTypeRef(), readTypeRef()};
    type->types = program.copy(ArrayRef<const Type *>(sides));
    break;
  }
  case 5:
    expectFields(tag, 1, "type");
    type->kind = Type::Kind::Tuple;
    type->types = readTypeRefs();
    break;
  case 6:
    expectFields(tag, 2, "type");
    type->kind = Type::Kind::App;
    type->id = readId();
    type->args = readTypeArgs();
    break;
  case 7:
    expectFields(tag, 3, "type");
    type->kind = Type::Kind::Exist;
    type->vars = readList<KindedId>([&] { return readKindedId(); });
    type->constraint = readConstraint();
    type->result = readTypeRef();
    break;
  default:
    badTag(tag, "type");
  }
  return failed() ? nullptr : type;
}

const TypeArg *Reader::readTypeArg() {
  DepthGuard guard(*this);
  Tag tag = readTag();
  if (!expectFields(tag, 1, "type argument"))
    return nullptr;
  auto *arg = program.create<TypeArg>();
  switch (tag.value) {
  case 0:
    arg->kind = TypeArg::Kind::Nexp;
    arg->nexp = readNexp();
    break;
  case 1:
    arg->kind = TypeArg::Kind::Type;
    arg->type = readTypeRef();
    break;
  case 2:
    arg->kind = TypeArg::Kind::Bool;
    arg->constraint = readConstraint();
    break;
  default:
    badTag(tag, "type argument");
  }
  return arg;
}

const Nexp *Reader::readNexp() {
  DepthGuard guard(*this);
  Tag tag = readTag();
  auto *n = program.create<Nexp>();
  auto binary = [&](Nexp::Kind kind) {
    if (!expectFields(tag, 2, "n-expression"))
      return;
    n->kind = kind;
    n->lhs = readNexp();
    n->rhs = readNexp();
  };
  switch (tag.value) {
  case 0:
    expectFields(tag, 1, "n-expression");
    n->kind = Nexp::Kind::Id;
    n->id = readId();
    break;
  case 1:
    expectFields(tag, 1, "n-expression");
    n->kind = Nexp::Kind::Var;
    n->kid = readKid();
    break;
  case 2:
    expectFields(tag, 1, "n-expression");
    n->kind = Nexp::Kind::Constant;
    n->constant = readInteger();
    break;
  case 3:
    expectFields(tag, 2, "n-expression");
    n->kind = Nexp::Kind::App;
    n->id = readId();
    n->args = readNexps();
    break;
  case 4:
    expectFields(tag, 3, "n-expression");
    n->kind = Nexp::Kind::If;
    n->cond = readConstraint();
    n->lhs = readNexp();
    n->rhs = readNexp();
    break;
  case 5:
    binary(Nexp::Kind::Times);
    break;
  case 6:
    binary(Nexp::Kind::Sum);
    break;
  case 7:
    binary(Nexp::Kind::Minus);
    break;
  case 8:
    expectFields(tag, 1, "n-expression");
    n->kind = Nexp::Kind::Exp;
    n->lhs = readNexp();
    break;
  case 9:
    expectFields(tag, 1, "n-expression");
    n->kind = Nexp::Kind::Neg;
    n->lhs = readNexp();
    break;
  default:
    badTag(tag, "n-expression");
  }
  return n;
}

const Constraint *Reader::readConstraint() {
  DepthGuard guard(*this);
  Tag tag = readTag();
  auto *c = program.create<Constraint>();
  auto args = [&](Constraint::Kind kind) {
    if (!expectFields(tag, 2, "constraint"))
      return;
    c->kind = kind;
    c->lhsArg = readTypeArg();
    c->rhsArg = readTypeArg();
  };
  auto nexps = [&](Constraint::Kind kind) {
    if (!expectFields(tag, 2, "constraint"))
      return;
    c->kind = kind;
    c->lhsNexp = readNexp();
    c->rhsNexp = readNexp();
  };
  auto constraints = [&](Constraint::Kind kind) {
    if (!expectFields(tag, 2, "constraint"))
      return;
    c->kind = kind;
    c->lhs = readConstraint();
    c->rhs = readConstraint();
  };
  switch (tag.value) {
  case 0:
    args(Constraint::Kind::Equal);
    break;
  case 1:
    args(Constraint::Kind::NotEqual);
    break;
  case 2:
    nexps(Constraint::Kind::Ge);
    break;
  case 3:
    nexps(Constraint::Kind::Gt);
    break;
  case 4:
    nexps(Constraint::Kind::Le);
    break;
  case 5:
    nexps(Constraint::Kind::Lt);
    break;
  case 6:
    expectFields(tag, 2, "constraint");
    c->kind = Constraint::Kind::Set;
    c->lhsNexp = readNexp();
    c->set = readList<Integer>([&] { return readInteger(); });
    break;
  case 7:
    constraints(Constraint::Kind::And);
    break;
  case 8:
    constraints(Constraint::Kind::Or);
    break;
  case 9:
    expectFields(tag, 2, "constraint");
    c->kind = Constraint::Kind::App;
    c->id = readId();
    c->args = readTypeArgs();
    break;
  case 10:
    expectFields(tag, 1, "constraint");
    c->kind = Constraint::Kind::Id;
    c->id = readId();
    break;
  case 11:
    expectFields(tag, 1, "constraint");
    c->kind = Constraint::Kind::Var;
    c->kid = readKid();
    break;
  case 12:
    expectFields(tag, 0, "constraint");
    c->kind = Constraint::Kind::True;
    break;
  case 13:
    expectFields(tag, 0, "constraint");
    c->kind = Constraint::Kind::False;
    break;
  default:
    badTag(tag, "constraint");
  }
  return c;
}

ArrayRef<QuantItem> Reader::readQuant() {
  return readList<QuantItem>([&] {
    Tag tag = readTag();
    QuantItem item;
    if (!expectFields(tag, 1, "quantifier"))
      return item;
    if (tag.value == 0) {
      item.var = readKindedId();
    } else if (tag.value == 1) {
      item.isConstraint = true;
      item.constraint = readConstraint();
    } else {
      badTag(tag, "quantifier");
    }
    return item;
  });
}

TypeScheme Reader::readTypeScheme() {
  expectArray(2, "type scheme");
  TypeScheme scheme;
  scheme.quant = readQuant();
  scheme.type = readTypeRef();
  return scheme;
}

const TypeScheme *Reader::readTypeAnnot() {
  Object object = next();
  if (object.Kind == MPType::Nil)
    return nullptr;
  expectArray(object, 2, "type annotation");
  auto *scheme = program.create<TypeScheme>();
  scheme->quant = readQuant();
  scheme->type = readTypeRef();
  return scheme;
}

/// Returns whether the text is groups of the allowed digits separated by
/// single underscores. Empty text is a literal of width zero.
static bool isDigitGroups(StringRef text, StringRef allowed) {
  if (text.empty())
    return true;
  if (text.starts_with("_") || text.ends_with("_") || text.contains("__"))
    return false;
  for (char c : text)
    if (c != '_' && !allowed.contains(c))
      return false;
  return true;
}

Lit Reader::readLit() {
  Tag tag = readTag();
  Lit lit;
  switch (tag.value) {
  case 0:
    expectFields(tag, 0, "literal");
    lit.kind = Lit::Kind::Unit;
    break;
  case 1:
    expectFields(tag, 0, "literal");
    lit.kind = Lit::Kind::True;
    break;
  case 2:
    expectFields(tag, 0, "literal");
    lit.kind = Lit::Kind::False;
    break;
  case 3:
    expectFields(tag, 1, "literal");
    lit.kind = Lit::Kind::Num;
    lit.num = readInteger();
    break;
  case 4:
    expectFields(tag, 1, "literal");
    lit.kind = Lit::Kind::Hex;
    lit.text = readString();
    if (!failed() && !isDigitGroups(lit.text, "0123456789ABCDEF"))
      fail("malformed hexadecimal literal " + lit.text);
    break;
  case 5:
    expectFields(tag, 1, "literal");
    lit.kind = Lit::Kind::Bin;
    lit.text = readString();
    if (!failed() && !isDigitGroups(lit.text, "01"))
      fail("malformed binary literal " + lit.text);
    break;
  case 6:
    expectFields(tag, 1, "literal");
    lit.kind = Lit::Kind::String;
    lit.text = readString();
    break;
  case 7:
    expectFields(tag, 2, "literal");
    lit.kind = Lit::Kind::Real;
    lit.num = readInteger();
    lit.den = readInteger();
    break;
  default:
    badTag(tag, "literal");
  }
  return lit;
}

const Value *Reader::readValue() {
  DepthGuard guard(*this);
  Tag tag = readTag();
  auto *v = program.create<Value>();
  auto values = [&](Value::Kind kind) {
    if (!expectFields(tag, 1, "value"))
      return;
    v->kind = kind;
    v->elements = readValues();
  };
  switch (tag.value) {
  case 0:
    expectFields(tag, 1, "value");
    v->kind = Value::Kind::Bitvector;
    v->text = readString();
    if (!failed() && v->text.find_first_not_of("01") != StringRef::npos)
      fail("malformed bitvector value " + v->text);
    break;
  case 1:
    values(Value::Kind::Vector);
    break;
  case 2:
    values(Value::Kind::List);
    break;
  case 3:
    expectFields(tag, 1, "value");
    v->kind = Value::Kind::Int;
    v->num = readInteger();
    break;
  case 4:
    expectFields(tag, 2, "value");
    v->kind = Value::Kind::Real;
    v->num = readInteger();
    v->den = readInteger();
    break;
  case 5:
    expectFields(tag, 1, "value");
    v->kind = Value::Kind::Bool;
    v->boolean = readBool();
    break;
  case 6:
    values(Value::Kind::Tuple);
    break;
  case 7:
    expectFields(tag, 0, "value");
    v->kind = Value::Kind::Unit;
    break;
  case 8:
    expectFields(tag, 1, "value");
    v->kind = Value::Kind::String;
    v->text = readString();
    break;
  case 9:
    expectFields(tag, 1, "value");
    v->kind = Value::Kind::Ref;
    v->id = readId();
    break;
  case 10:
    expectFields(tag, 1, "value");
    v->kind = Value::Kind::Member;
    v->id = readId();
    break;
  case 11:
    expectFields(tag, 2, "value");
    v->kind = Value::Kind::Ctor;
    v->id = readId();
    v->elements = readValues();
    break;
  case 12:
    expectFields(tag, 1, "value");
    v->kind = Value::Kind::Record;
    v->fields = readList<ValueField>([&] {
      expectArray(2, "value field");
      ValueField field;
      field.id = readId();
      field.value = readValue();
      return field;
    });
    break;
  default:
    badTag(tag, "value");
  }
  return v;
}

const TypPat *Reader::readTypPat() {
  DepthGuard guard(*this);
  Tag tag = readTag();
  auto *tp = program.create<TypPat>();
  switch (tag.value) {
  case 0:
    expectFields(tag, 0, "type pattern");
    tp->kind = TypPat::Kind::Wild;
    break;
  case 1:
    expectFields(tag, 1, "type pattern");
    tp->kind = TypPat::Kind::Var;
    tp->kid = readKid();
    break;
  case 2:
    expectFields(tag, 2, "type pattern");
    tp->kind = TypPat::Kind::App;
    tp->id = readId();
    tp->args = readList<const TypPat *>([&] { return readTypPat(); });
    break;
  default:
    badTag(tag, "type pattern");
  }
  return tp;
}

void Reader::readStructName(bool &hasName, Id &name) {
  Object object = next();
  hasName = object.Kind != MPType::Nil;
  if (hasName)
    name = asId(object);
}

Pat *Reader::readPat(bool mapping) {
  DepthGuard guard(*this);
  expectArray(5, mapping ? "mapping pattern" : "pattern");
  Location loc = readLocation();
  Tag tag = readTag();
  Pat *pat = mapping ? readMPatDesc(tag) : readPatDesc(tag);
  Annotation annot = readAnnotationTail(loc);
  if (failed() || !pat)
    return nullptr;
  pat->annot = annot;
  pat->isMapping = mapping;
  return pat;
}

ArrayRef<FieldPat> Reader::readFieldPats(bool mapping) {
  return readList<FieldPat>([&] {
    expectArray(2, "field pattern");
    FieldPat field;
    field.field = readId();
    field.pat = readPat(mapping);
    return field;
  });
}

Pat *Reader::readPatDesc(const Tag &tag) {
  using K = Pat::Kind;
  auto list = [&](K kind) -> Pat * {
    if (!expectFields(tag, 1, "pattern"))
      return nullptr;
    auto *p = program.create<ListPat>(kind);
    p->elements = readPats(false);
    return p;
  };
  auto binary = [&](K kind) -> Pat * {
    if (!expectFields(tag, 2, "pattern"))
      return nullptr;
    auto *p = program.create<BinaryPat>(kind);
    p->lhs = readPat(false);
    p->rhs = readPat(false);
    return p;
  };
  switch (tag.value) {
  case 0: {
    if (!expectFields(tag, 1, "pattern"))
      return nullptr;
    auto *p = program.create<LitPat>();
    p->lit = readLit();
    return p;
  }
  case 1:
    if (!expectFields(tag, 0, "pattern"))
      return nullptr;
    return program.create<WildPat>();
  case 2:
    return binary(K::Or);
  case 3: {
    if (!expectFields(tag, 1, "pattern"))
      return nullptr;
    auto *p = program.create<NotPat>();
    p->pat = readPat(false);
    return p;
  }
  case 4: {
    if (!expectFields(tag, 2, "pattern"))
      return nullptr;
    auto *p = program.create<AsPat>();
    p->pat = readPat(false);
    p->id = readId();
    return p;
  }
  case 5: {
    if (!expectFields(tag, 2, "pattern"))
      return nullptr;
    auto *p = program.create<TypPatNode>();
    p->type = readTypeRef();
    p->pat = readPat(false);
    return p;
  }
  case 6: {
    if (!expectFields(tag, 1, "pattern"))
      return nullptr;
    auto *p = program.create<IdPat>();
    p->id = readId();
    return p;
  }
  case 7: {
    if (!expectFields(tag, 2, "pattern"))
      return nullptr;
    auto *p = program.create<VarPat>();
    p->pat = readPat(false);
    p->typPat = readTypPat();
    return p;
  }
  case 8: {
    if (!expectFields(tag, 2, "pattern"))
      return nullptr;
    auto *p = program.create<AppPat>();
    p->id = readId();
    p->args = readPats(false);
    return p;
  }
  case 9:
    return list(K::Vector);
  case 10:
    return list(K::VectorConcat);
  case 11: {
    if (!expectFields(tag, 3, "pattern"))
      return nullptr;
    auto *p = program.create<VectorSubrangePat>();
    p->id = readId();
    p->high = readInteger();
    p->low = readInteger();
    return p;
  }
  case 12:
    return list(K::Tuple);
  case 13:
    return list(K::List);
  case 14:
    return binary(K::Cons);
  case 15:
    return list(K::StringAppend);
  case 16: {
    if (!expectFields(tag, 3, "pattern"))
      return nullptr;
    auto *p = program.create<StructPat>();
    readStructName(p->hasName, p->name);
    p->fields = readFieldPats(false);
    p->wildcard = readBool();
    return p;
  }
  default:
    badTag(tag, "pattern");
    return nullptr;
  }
}

Pat *Reader::readMPatDesc(const Tag &tag) {
  using K = Pat::Kind;
  auto list = [&](K kind) -> Pat * {
    if (!expectFields(tag, 1, "mapping pattern"))
      return nullptr;
    auto *p = program.create<ListPat>(kind);
    p->elements = readPats(true);
    return p;
  };
  switch (tag.value) {
  case 0: {
    if (!expectFields(tag, 1, "mapping pattern"))
      return nullptr;
    auto *p = program.create<LitPat>();
    p->lit = readLit();
    return p;
  }
  case 1: {
    if (!expectFields(tag, 1, "mapping pattern"))
      return nullptr;
    auto *p = program.create<IdPat>();
    p->id = readId();
    return p;
  }
  case 2: {
    if (!expectFields(tag, 2, "mapping pattern"))
      return nullptr;
    auto *p = program.create<AppPat>();
    p->id = readId();
    p->args = readPats(true);
    return p;
  }
  case 3:
    return list(K::Vector);
  case 4:
    return list(K::VectorConcat);
  case 5: {
    if (!expectFields(tag, 3, "mapping pattern"))
      return nullptr;
    auto *p = program.create<VectorSubrangePat>();
    p->id = readId();
    p->high = readInteger();
    p->low = readInteger();
    return p;
  }
  case 6:
    return list(K::Tuple);
  case 7:
    return list(K::List);
  case 8: {
    if (!expectFields(tag, 2, "mapping pattern"))
      return nullptr;
    auto *p = program.create<BinaryPat>(K::Cons);
    p->lhs = readPat(true);
    p->rhs = readPat(true);
    return p;
  }
  case 9:
    return list(K::StringAppend);
  case 10: {
    if (!expectFields(tag, 2, "mapping pattern"))
      return nullptr;
    auto *p = program.create<TypPatNode>();
    p->pat = readPat(true);
    p->type = readTypeRef();
    return p;
  }
  case 11: {
    if (!expectFields(tag, 2, "mapping pattern"))
      return nullptr;
    auto *p = program.create<AsPat>();
    p->pat = readPat(true);
    p->id = readId();
    return p;
  }
  case 12: {
    if (!expectFields(tag, 2, "mapping pattern"))
      return nullptr;
    auto *p = program.create<StructPat>();
    readStructName(p->hasName, p->name);
    p->fields = readFieldPats(true);
    return p;
  }
  default:
    badTag(tag, "mapping pattern");
    return nullptr;
  }
}

Exp *Reader::readExp(const Object &head) {
  DepthGuard guard(*this);
  expectArray(head, 5, "expression");
  Location loc = readLocation();
  Tag tag = readTag();
  Exp *exp = readExpDesc(tag);
  Annotation annot = readAnnotationTail(loc);
  if (failed() || !exp)
    return nullptr;
  exp->annot = annot;
  return exp;
}

Exp *Reader::readOptionalExp() {
  Object object = next();
  if (object.Kind == MPType::Nil)
    return nullptr;
  return readExp(object);
}

PExp *Reader::readPExp(bool withoutBody) {
  expectArray(4, "match arm");
  auto *arm = program.create<PExp>();
  arm->annot = readAnnotation();
  arm->pat = readPat(false);
  arm->guard = readOptionalExp();
  arm->body = readOptionalExp();
  if (!failed() && withoutBody != (arm->body == nullptr))
    fail(withoutBody ? "expected a match arm without a body"
                     : "expected a match arm with a body");
  return arm;
}

ArrayRef<PExp *> Reader::readArms(bool lastWithoutBody) {
  size_t length = asArray(next());
  if (!failed() && lastWithoutBody && length == 0)
    fail("expected arms in a chain of matches");
  SmallVector<PExp *, 8> arms;
  for (size_t i = 0; i < length && !failed(); ++i)
    arms.push_back(readPExp(lastWithoutBody && i + 1 == length));
  if (failed())
    return {};
  return program.copy(ArrayRef<PExp *>(arms));
}

Exp *Reader::readMatchChain() {
  auto *head = program.create<MatchExp>(Exp::Kind::Match);
  head->exp = readExp();
  head->arms = readArms(true);
  SmallVector<MatchExp *, 64> links;
  size_t length = asArray(next());
  unsigned outer = depth;
  for (size_t i = 0; i < length && !failed(); ++i) {
    // Each link is nested one deeper than the previous match of the chain.
    enter(depth + 1);
    ++depth;
    expectArray(3, "match link");
    auto *link = program.create<MatchExp>(Exp::Kind::Match);
    link->annot = readAnnotation();
    link->exp = readExp();
    link->arms = readArms(true);
    links.push_back(link);
  }
  Exp *final = readExp();
  depth = outer;
  if (failed())
    return nullptr;
  auto *last = llvm::dyn_cast<MatchExp>(final);
  if (!last || last->kind != Exp::Kind::Match) {
    fail("expected a match at the end of a chain of matches");
    return nullptr;
  }
  if (!last->arms.empty() &&
      last->arms.back()->body->kind == Exp::Kind::Match) {
    fail("expected a chain for a match whose last arm is a match");
    return nullptr;
  }
  Exp *body = final;
  for (MatchExp *link : llvm::reverse(links)) {
    link->arms.back()->body = body;
    body = link;
  }
  head->arms.back()->body = body;
  return head;
}

ArrayRef<FExp *> Reader::readFExps() {
  return readList<FExp *>([&] {
    expectArray(3, "field expression");
    auto *field = program.create<FExp>();
    field->annot = readAnnotation();
    field->field = readId();
    field->value = readExp();
    return field;
  });
}

Exp *Reader::readExpDesc(const Tag &tag) {
  using K = Exp::Kind;
  auto list = [&](K kind) -> Exp * {
    if (!expectFields(tag, 1, "expression"))
      return nullptr;
    auto *e = program.create<ListExp>(kind);
    e->elements = readExps();
    return e;
  };
  auto unary = [&](K kind) -> Exp * {
    if (!expectFields(tag, 1, "expression"))
      return nullptr;
    auto *e = program.create<UnaryExp>(kind);
    e->exp = readExp();
    return e;
  };
  auto binary = [&](K kind) -> Exp * {
    if (!expectFields(tag, 2, "expression"))
      return nullptr;
    auto *e = program.create<BinaryExp>(kind);
    e->lhs = readExp();
    e->rhs = readExp();
    return e;
  };
  auto id = [&](K kind) -> Exp * {
    if (!expectFields(tag, 1, "expression"))
      return nullptr;
    auto *e = program.create<IdExp>(kind);
    e->id = readId();
    return e;
  };
  auto match = [&](K kind) -> Exp * {
    if (!expectFields(tag, 2, "expression"))
      return nullptr;
    auto *e = program.create<MatchExp>(kind);
    e->exp = readExp();
    e->arms = readArms(false);
    if (!failed() && kind == K::Match && !e->arms.empty() &&
        e->arms.back()->body->kind == K::Match)
      fail("expected a chain for a match whose last arm is a match");
    return e;
  };
  auto let = [&](K kind) -> Exp * {
    if (!expectFields(tag, 3, "expression"))
      return nullptr;
    auto *e = program.create<LetExp>(kind);
    e->pat = readPat(false);
    e->value = readExp();
    e->body = readExp();
    return e;
  };
  switch (tag.value) {
  case 0:
    return list(K::Block);
  case 1:
    return id(K::Id);
  case 2: {
    if (!expectFields(tag, 1, "expression"))
      return nullptr;
    auto *e = program.create<LitExp>();
    e->lit = readLit();
    return e;
  }
  case 3: {
    if (!expectFields(tag, 2, "expression"))
      return nullptr;
    auto *e = program.create<TypExp>();
    e->type = readTypeRef();
    e->exp = readExp();
    return e;
  }
  case 4: {
    if (!expectFields(tag, 2, "expression"))
      return nullptr;
    auto *e = program.create<AppExp>();
    e->id = readId();
    e->args = readExps();
    return e;
  }
  case 5:
    return list(K::Tuple);
  case 6: {
    if (!expectFields(tag, 3, "expression"))
      return nullptr;
    auto *e = program.create<IfExp>();
    e->cond = readExp();
    e->thenExp = readExp();
    e->elseExp = readExp();
    return e;
  }
  case 7: {
    if (!expectFields(tag, 4, "expression"))
      return nullptr;
    auto *e = program.create<LoopExp>();
    e->loop = readEnum<LoopKind>(2, "loop");
    e->measure = readOptionalExp();
    e->cond = readExp();
    e->body = readExp();
    return e;
  }
  case 8: {
    if (!expectFields(tag, 6, "expression"))
      return nullptr;
    auto *e = program.create<ForExp>();
    e->var = readId();
    e->from = readExp();
    e->to = readExp();
    e->step = readExp();
    e->order = readEnum<Order>(2, "order");
    e->body = readExp();
    return e;
  }
  case 9:
    return list(K::Vector);
  case 10:
    return binary(K::VectorAppend);
  case 11:
    return list(K::List);
  case 12:
    return binary(K::Cons);
  case 13: {
    if (!expectFields(tag, 2, "expression"))
      return nullptr;
    auto *e = program.create<StructExp>();
    readStructName(e->hasName, e->name);
    e->fields = readFExps();
    return e;
  }
  case 14: {
    if (!expectFields(tag, 2, "expression"))
      return nullptr;
    auto *e = program.create<StructUpdateExp>();
    e->exp = readExp();
    e->fields = readFExps();
    return e;
  }
  case 15: {
    if (!expectFields(tag, 2, "expression"))
      return nullptr;
    auto *e = program.create<FieldExp>();
    e->exp = readExp();
    e->field = readId();
    return e;
  }
  case 16:
    return match(K::Match);
  case 17:
    return let(K::Let);
  case 18: {
    if (!expectFields(tag, 2, "expression"))
      return nullptr;
    auto *e = program.create<AssignExp>();
    e->lexp = readLExp();
    e->value = readExp();
    return e;
  }
  case 19: {
    if (!expectFields(tag, 1, "expression"))
      return nullptr;
    auto *e = program.create<SizeofExp>();
    e->nexp = readNexp();
    return e;
  }
  case 20:
    return unary(K::Return);
  case 21:
    return unary(K::Exit);
  case 22: {
    if (!expectFields(tag, 1, "expression"))
      return nullptr;
    auto *e = program.create<ConfigExp>();
    e->key = readStrings();
    return e;
  }
  case 23:
    return id(K::Ref);
  case 24:
    return unary(K::Throw);
  case 25:
    return match(K::Try);
  case 26:
    return binary(K::Assert);
  case 27: {
    if (!expectFields(tag, 3, "expression"))
      return nullptr;
    auto *e = program.create<VarExp>();
    e->lexp = readLExp();
    e->value = readExp();
    e->body = readExp();
    return e;
  }
  case 28:
    if (!expectFields(tag, 0, "expression"))
      return nullptr;
    return program.create<UndefExp>();
  case 29:
    return let(K::InternalPlet);
  case 30:
    return unary(K::InternalReturn);
  case 31: {
    if (!expectFields(tag, 1, "expression"))
      return nullptr;
    auto *e = program.create<InternalValueExp>();
    e->value = readValue();
    return e;
  }
  case 32: {
    if (!expectFields(tag, 2, "expression"))
      return nullptr;
    auto *e = program.create<InternalAssumeExp>();
    e->constraint = readConstraint();
    e->exp = readExp();
    return e;
  }
  case 33: {
    if (!expectFields(tag, 1, "expression"))
      return nullptr;
    auto *e = program.create<ConstraintExp>();
    e->constraint = readConstraint();
    return e;
  }
  case 34:
    if (!expectFields(tag, 4, "expression"))
      return nullptr;
    return readMatchChain();
  default:
    badTag(tag, "expression");
    return nullptr;
  }
}

LExp *Reader::readLExp() {
  DepthGuard guard(*this);
  expectArray(5, "l-expression");
  Location loc = readLocation();
  Tag tag = readTag();
  LExp *lexp = readLExpDesc(tag);
  Annotation annot = readAnnotationTail(loc);
  if (failed() || !lexp)
    return nullptr;
  lexp->annot = annot;
  return lexp;
}

LExp *Reader::readLExpDesc(const Tag &tag) {
  using K = LExp::Kind;
  auto list = [&](K kind) -> LExp * {
    if (!expectFields(tag, 1, "l-expression"))
      return nullptr;
    auto *l = program.create<ListLExp>(kind);
    l->elements = readLExps();
    return l;
  };
  switch (tag.value) {
  case 0: {
    if (!expectFields(tag, 1, "l-expression"))
      return nullptr;
    auto *l = program.create<IdLExp>();
    l->id = readId();
    return l;
  }
  case 1: {
    if (!expectFields(tag, 1, "l-expression"))
      return nullptr;
    auto *l = program.create<DerefLExp>();
    l->exp = readExp();
    return l;
  }
  case 2: {
    if (!expectFields(tag, 2, "l-expression"))
      return nullptr;
    auto *l = program.create<TypLExp>();
    l->type = readTypeRef();
    l->id = readId();
    return l;
  }
  case 3:
    return list(K::Tuple);
  case 4:
    return list(K::VectorConcat);
  case 5: {
    if (!expectFields(tag, 2, "l-expression"))
      return nullptr;
    auto *l = program.create<VectorLExp>();
    l->lexp = readLExp();
    l->index = readExp();
    return l;
  }
  case 6: {
    if (!expectFields(tag, 3, "l-expression"))
      return nullptr;
    auto *l = program.create<VectorRangeLExp>();
    l->lexp = readLExp();
    l->high = readExp();
    l->low = readExp();
    return l;
  }
  case 7: {
    if (!expectFields(tag, 2, "l-expression"))
      return nullptr;
    auto *l = program.create<FieldLExp>();
    l->lexp = readLExp();
    l->field = readId();
    return l;
  }
  default:
    badTag(tag, "l-expression");
    return nullptr;
  }
}

MPExp *Reader::readMPExp() {
  expectArray(3, "mapping arm");
  auto *arm = program.create<MPExp>();
  arm->annot = readAnnotation();
  arm->pat = readPat(true);
  arm->guard = readOptionalExp();
  return arm;
}

Funcl *Reader::readFuncl() {
  expectArray(4, "function clause");
  auto *funcl = program.create<Funcl>();
  funcl->defAnnot = readDefAnnot();
  funcl->annot = readAnnotation();
  funcl->id = readId();
  funcl->pexp = readPExp(false);
  return funcl;
}

Mapcl *Reader::readMapcl() {
  expectArray(3, "mapping clause");
  auto *mapcl = program.create<Mapcl>();
  mapcl->defAnnot = readDefAnnot();
  mapcl->annot = readAnnotation();
  Tag tag = readTag();
  switch (tag.value) {
  case 0:
    expectFields(tag, 2, "mapping clause");
    mapcl->kind = Mapcl::Kind::Bidir;
    mapcl->left = readMPExp();
    mapcl->right = readMPExp();
    break;
  case 1:
    expectFields(tag, 1, "mapping clause");
    mapcl->kind = Mapcl::Kind::Forwards;
    mapcl->pexp = readPExp(false);
    break;
  case 2:
    expectFields(tag, 1, "mapping clause");
    mapcl->kind = Mapcl::Kind::Backwards;
    mapcl->pexp = readPExp(false);
    break;
  default:
    badTag(tag, "mapping clause");
  }
  return mapcl;
}

RecOpt Reader::readRecOpt() {
  Tag tag = readTag();
  RecOpt rec;
  switch (tag.value) {
  case 0:
    expectFields(tag, 0, "recursion");
    rec.kind = RecOpt::Kind::NonRec;
    break;
  case 1:
    expectFields(tag, 0, "recursion");
    rec.kind = RecOpt::Kind::Rec;
    break;
  case 2:
    expectFields(tag, 2, "recursion");
    rec.kind = RecOpt::Kind::Measure;
    rec.pat = readPat(false);
    rec.exp = readExp();
    break;
  default:
    badTag(tag, "recursion");
  }
  return rec;
}

FunDef *Reader::readFunDef() {
  expectArray(4, "function definition");
  auto *fun = program.create<FunDef>();
  fun->annot = readAnnotation();
  fun->rec = readRecOpt();
  fun->typeAnnot = readTypeAnnot();
  fun->clauses = readList<Funcl *>([&] { return readFuncl(); });
  return fun;
}

TypeUnion Reader::readTypeUnion() {
  expectArray(3, "union constructor");
  TypeUnion tu;
  tu.defAnnot = readDefAnnot();
  tu.type = readTypeRef();
  tu.id = readId();
  return tu;
}

RecordField Reader::readRecordField() {
  expectArray(3, "record field");
  RecordField field;
  field.defAnnot = readDefAnnot();
  field.id = readId();
  field.type = readTypeRef();
  return field;
}

const IndexRange *Reader::readIndexRange() {
  DepthGuard guard(*this);
  Tag tag = readTag();
  auto *range = program.create<IndexRange>();
  switch (tag.value) {
  case 0:
    expectFields(tag, 1, "index range");
    range->kind = IndexRange::Kind::Single;
    range->high = readNexp();
    break;
  case 1:
    expectFields(tag, 2, "index range");
    range->kind = IndexRange::Kind::Range;
    range->high = readNexp();
    range->low = readNexp();
    break;
  case 2:
    expectFields(tag, 2, "index range");
    range->kind = IndexRange::Kind::Concat;
    range->lhs = readIndexRange();
    range->rhs = readIndexRange();
    break;
  default:
    badTag(tag, "index range");
  }
  return range;
}

TypeDef *Reader::readTypeDef() {
  expectArray(2, "type definition");
  auto *td = program.create<TypeDef>();
  td->annot = readAnnotation();
  Tag tag = readTag();
  switch (tag.value) {
  case 0:
    expectFields(tag, 3, "type definition");
    td->kind = TypeDef::Kind::Abbrev;
    td->id = readId();
    td->quant = readQuant();
    td->abbrev = readTypeArg();
    break;
  case 1:
    expectFields(tag, 4, "type definition");
    td->kind = TypeDef::Kind::Record;
    td->id = readId();
    td->quant = readQuant();
    td->fields = readRecordFields();
    td->flag = readBool();
    break;
  case 2:
    expectFields(tag, 4, "type definition");
    td->kind = TypeDef::Kind::Variant;
    td->id = readId();
    td->quant = readQuant();
    td->unions = readList<TypeUnion>([&] { return readTypeUnion(); });
    td->flag = readBool();
    break;
  case 3:
    expectFields(tag, 3, "type definition");
    td->kind = TypeDef::Kind::Enum;
    td->id = readId();
    td->members = readList<EnumMember>([&] {
      expectArray(2, "enumeration member");
      EnumMember member;
      member.defAnnot = readDefAnnot();
      member.id = readId();
      return member;
    });
    td->flag = readBool();
    break;
  case 4: {
    expectFields(tag, 3, "type definition");
    td->kind = TypeDef::Kind::Abstract;
    td->id = readId();
    td->abstractKind = readEnum<VarKind>(3, "kind");
    Object key = next();
    if (key.Kind != MPType::Nil) {
      td->hasConfigKey = true;
      size_t length = asArray(key);
      SmallVector<StringRef, 4> parts;
      for (size_t i = 0; i < length && !failed(); ++i)
        parts.push_back(readString());
      td->configKey = program.copy(ArrayRef<StringRef>(parts));
    }
    break;
  }
  case 5:
    expectFields(tag, 3, "type definition");
    td->kind = TypeDef::Kind::Bitfield;
    td->id = readId();
    td->bitfieldType = readTypeRef();
    td->bitfields = readList<BitfieldField>([&] {
      expectArray(3, "bitfield field");
      BitfieldField field;
      field.defAnnot = readDefAnnot();
      field.id = readId();
      field.range = readIndexRange();
      return field;
    });
    break;
  default:
    badTag(tag, "type definition");
  }
  return td;
}

ValSpec *Reader::readValSpec() {
  expectArray(4, "value specification");
  auto *spec = program.create<ValSpec>();
  spec->annot = readAnnotation();
  spec->scheme = readTypeScheme();
  spec->id = readId();
  Object ext = next();
  if (ext.Kind != MPType::Nil) {
    expectArray(ext, 2, "extern");
    spec->isExtern = true;
    spec->pure = readBool();
    spec->bindings = readList<ExternBinding>([&] {
      expectArray(2, "extern binding");
      ExternBinding binding;
      binding.target = readString();
      binding.name = readString();
      return binding;
    });
  }
  return spec;
}

Scattered *Reader::readScattered() {
  expectArray(2, "scattered definition");
  auto *sd = program.create<Scattered>();
  sd->annot = readAnnotation();
  Tag tag = readTag();
  using K = Scattered::Kind;
  switch (tag.value) {
  case 0:
    expectFields(tag, 2, "scattered definition");
    sd->kind = K::Function;
    sd->id = readId();
    sd->typeAnnot = readTypeAnnot();
    break;
  case 1:
    expectFields(tag, 1, "scattered definition");
    sd->kind = K::Funcl;
    sd->funcl = readFuncl();
    break;
  case 2:
    expectFields(tag, 2, "scattered definition");
    sd->kind = K::Variant;
    sd->id = readId();
    sd->quant = readQuant();
    break;
  case 3:
    expectFields(tag, 2, "scattered definition");
    sd->kind = K::UnionClause;
    sd->id = readId();
    sd->unionClause = readTypeUnion();
    break;
  case 4:
    expectFields(tag, 4, "scattered definition");
    sd->kind = K::InternalUnionRecord;
    sd->id = readId();
    sd->recordId = readId();
    sd->quant = readQuant();
    sd->fields = readRecordFields();
    break;
  case 5:
    expectFields(tag, 2, "scattered definition");
    sd->kind = K::Mapping;
    sd->id = readId();
    sd->typeAnnot = readTypeAnnot();
    break;
  case 6:
    expectFields(tag, 2, "scattered definition");
    sd->kind = K::Mapcl;
    sd->id = readId();
    sd->mapcl = readMapcl();
    break;
  case 7:
    expectFields(tag, 1, "scattered definition");
    sd->kind = K::Enum;
    sd->id = readId();
    break;
  case 8:
    expectFields(tag, 2, "scattered definition");
    sd->kind = K::EnumClause;
    sd->id = readId();
    sd->member = readId();
    break;
  case 9:
    expectFields(tag, 1, "scattered definition");
    sd->kind = K::End;
    sd->id = readId();
    break;
  default:
    badTag(tag, "scattered definition");
  }
  return sd;
}

Subst Reader::readSubst() {
  Tag tag = readTag();
  Subst subst;
  if (!expectFields(tag, 2, "substitution"))
    return subst;
  if (tag.value == 0) {
    subst.isType = true;
    subst.kid = readKid();
    subst.arg = readTypeArg();
  } else if (tag.value == 1) {
    subst.from = readId();
    subst.to = readId();
  } else {
    badTag(tag, "substitution");
  }
  return subst;
}

Def *Reader::readDef() {
  expectArray(2, "definition");
  DefAnnot annot = readDefAnnot();
  Def *def = readDefDesc(readTag());
  if (failed() || !def)
    return nullptr;
  def->annot = annot;
  return def;
}

Def *Reader::readDefDesc(const Tag &tag) {
  switch (tag.value) {
  case 0: {
    if (!expectFields(tag, 1, "definition"))
      return nullptr;
    auto *d = program.create<TypeDefDef>();
    d->typeDef = readTypeDef();
    return d;
  }
  case 1: {
    if (!expectFields(tag, 1, "definition"))
      return nullptr;
    auto *d = program.create<ConstraintDef>();
    d->constraint = readConstraint();
    return d;
  }
  case 2: {
    if (!expectFields(tag, 1, "definition"))
      return nullptr;
    auto *d = program.create<FunDefDef>();
    d->funDef = readFunDef();
    return d;
  }
  case 3: {
    if (!expectFields(tag, 4, "definition"))
      return nullptr;
    auto *d = program.create<MapDef>();
    d->mapAnnot = readAnnotation();
    d->id = readId();
    d->typeAnnot = readTypeAnnot();
    d->clauses = readList<Mapcl *>([&] { return readMapcl(); });
    return d;
  }
  case 4: {
    if (!expectFields(tag, 1, "definition"))
      return nullptr;
    auto *d = program.create<ImplDef>();
    d->funcl = readFuncl();
    return d;
  }
  case 5: {
    if (!expectFields(tag, 2, "definition"))
      return nullptr;
    auto *d = program.create<LetDef>();
    d->pat = readPat(false);
    d->exp = readExp();
    return d;
  }
  case 6: {
    if (!expectFields(tag, 1, "definition"))
      return nullptr;
    auto *d = program.create<ValDef>();
    d->spec = readValSpec();
    return d;
  }
  case 7: {
    if (!expectFields(tag, 4, "definition"))
      return nullptr;
    auto *d = program.create<OutcomeDef>();
    d->id = readId();
    d->scheme = readTypeScheme();
    d->params = readQuant();
    DepthGuard guard(*this);
    d->defs = readList<Def *>([&] { return readDef(); });
    return d;
  }
  case 8: {
    if (!expectFields(tag, 3, "definition"))
      return nullptr;
    auto *d = program.create<InstantiationDef>();
    d->instAnnot = readAnnotation();
    d->id = readId();
    d->substs = readList<Subst>([&] { return readSubst(); });
    return d;
  }
  case 9: {
    if (!expectFields(tag, 3, "definition"))
      return nullptr;
    auto *d = program.create<FixityDef>();
    d->prec = readEnum<FixityDef::Prec>(3, "precedence");
    d->level = readInteger();
    d->id = readId();
    return d;
  }
  case 10: {
    if (!expectFields(tag, 2, "definition"))
      return nullptr;
    auto *d = program.create<OverloadDef>();
    d->id = readId();
    d->overloads = readIds();
    return d;
  }
  case 11: {
    if (!expectFields(tag, 1, "definition"))
      return nullptr;
    auto *d = program.create<DefaultDef>();
    d->order = readEnum<Order>(2, "order");
    return d;
  }
  case 12: {
    if (!expectFields(tag, 1, "definition"))
      return nullptr;
    auto *d = program.create<ScatteredDef>();
    d->scattered = readScattered();
    return d;
  }
  case 13: {
    if (!expectFields(tag, 3, "definition"))
      return nullptr;
    auto *d = program.create<MeasureDef>();
    d->id = readId();
    d->pat = readPat(false);
    d->exp = readExp();
    return d;
  }
  case 14: {
    if (!expectFields(tag, 2, "definition"))
      return nullptr;
    auto *d = program.create<LoopMeasuresDef>();
    d->id = readId();
    d->measures = readList<LoopMeasure>([&] {
      expectArray(2, "loop measure");
      LoopMeasure measure;
      measure.loop = readEnum<LoopKind>(2, "loop");
      measure.exp = readExp();
      return measure;
    });
    return d;
  }
  case 15: {
    if (!expectFields(tag, 4, "definition"))
      return nullptr;
    auto *d = program.create<RegisterDef>();
    d->regAnnot = readAnnotation();
    d->type = readTypeRef();
    d->id = readId();
    d->init = readOptionalExp();
    return d;
  }
  case 16: {
    if (!expectFields(tag, 1, "definition"))
      return nullptr;
    auto *d = program.create<InternalMutrecDef>();
    d->funDefs = readList<FunDef *>([&] { return readFunDef(); });
    return d;
  }
  case 17: {
    if (!expectFields(tag, 2, "definition"))
      return nullptr;
    auto *d = program.create<PragmaDef>();
    d->name = readString();
    Tag pragma = readTag();
    if (!expectFields(pragma, 1, "pragma"))
      return nullptr;
    if (pragma.value == 0) {
      d->line = readString();
    } else if (pragma.value == 1) {
      d->isStructured = true;
      d->fields = readAttrFields();
    } else {
      badTag(pragma, "pragma");
    }
    return d;
  }
  default:
    badTag(tag, "definition");
    return nullptr;
  }
}

llvm::Error Reader::run() {
  Object header = next();
  size_t headerLength = asArray(header);
  StringRef magic = headerLength >= 1 ? readString() : StringRef();
  int64_t version = headerLength >= 2 ? readInt() : 0;
  if (!failed() && magic != "sail-ast")
    fail("not a serialized Sail AST");
  if (!failed() && version != serializationVersion)
    fail("unsupported serialization version " + llvm::Twine(version) +
         ", expected " + llvm::Twine(serializationVersion));
  if (!failed() && headerLength != 3)
    fail("expected 3 elements in header, found " + llvm::Twine(headerLength));
  program.setSailVersion(readString());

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
      peakDepth = 0;
      if (Type *type = readTypeDesc(readTag())) {
        unsigned height = peakDepth + 1;
        enter(height);
        program.addType(type);
        typeHeights.push_back(height);
      }
      break;
    case 2:
      if (Def *def = readDef())
        program.addDef(def);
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
isakit::sail::readProgram(std::unique_ptr<llvm::MemoryBuffer> input) {
  auto program = std::make_unique<Program>(std::move(input));
  if (llvm::Error error = Reader(*program).run())
    return std::move(error);
  return std::move(program);
}

llvm::Expected<std::unique_ptr<Program>>
isakit::sail::readProgramFile(StringRef path) {
  llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>> buffer =
      llvm::MemoryBuffer::getFileOrSTDIN(path, false, false);
  if (std::error_code ec = buffer.getError())
    return llvm::createStringError(ec,
                                   "cannot read " + path + ": " + ec.message());
  return readProgram(std::move(*buffer));
}
