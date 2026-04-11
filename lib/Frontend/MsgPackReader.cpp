#include "slkit/Frontend/MsgPackReader.h"
#include "llvm/BinaryFormat/MsgPackReader.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/FormatVariadic.h"

using namespace slkit;
using namespace slkit::ast;
using namespace llvm;

// ---------------------------------------------------------------------------
// Helper: wraps llvm::msgpack::Reader with convenience methods.
// ---------------------------------------------------------------------------

namespace {

class ASTReader {
  msgpack::Reader R;

  // Read a single msgpack object, returning error on EOF or read failure.
  Expected<msgpack::Object> next() {
    msgpack::Object obj;
    auto res = R.read(obj);
    if (!res)
      return res.takeError();
    if (!*res)
      return make_error<StringError>("unexpected end of msgpack input",
                                     inconvertibleErrorCode());
    return obj;
  }

  Expected<int64_t> readInt() {
    auto obj = next();
    if (!obj)
      return obj.takeError();
    if (obj->Kind == msgpack::Type::Int)
      return obj->Int;
    if (obj->Kind == msgpack::Type::UInt)
      return static_cast<int64_t>(obj->UInt);
    return make_error<StringError>("expected int", inconvertibleErrorCode());
  }

  Expected<std::string> readString() {
    auto obj = next();
    if (!obj)
      return obj.takeError();
    if (obj->Kind != msgpack::Type::String)
      return make_error<StringError>("expected string",
                                     inconvertibleErrorCode());
    return obj->Raw.str();
  }

  Expected<bool> readBool() {
    auto obj = next();
    if (!obj)
      return obj.takeError();
    if (obj->Kind != msgpack::Type::Boolean)
      return make_error<StringError>("expected bool", inconvertibleErrorCode());
    return obj->Bool;
  }

  // Read the start of an array. Returns the number of elements.
  Expected<size_t> readArrayHeader() {
    auto obj = next();
    if (!obj)
      return obj.takeError();
    if (obj->Kind != msgpack::Type::Array)
      return make_error<StringError>("expected array",
                                     inconvertibleErrorCode());
    return obj->Length;
  }

  // Read the 5 position fields from an annotated wrapper
  // (called after the 6-element array header has been consumed).
  Expected<std::pair<Position, Position>> readPositionFields() {
    auto fname = readString();
    if (!fname)
      return fname.takeError();
    auto sl = readInt();
    if (!sl)
      return sl.takeError();
    auto sc = readInt();
    if (!sc)
      return sc.takeError();
    auto el = readInt();
    if (!el)
      return el.takeError();
    auto ec = readInt();
    if (!ec)
      return ec.takeError();
    Position posEnd{*fname, static_cast<int>(*el), static_cast<int>(*ec)};
    Position posStart{std::move(*fname), static_cast<int>(*sl),
                      static_cast<int>(*sc)};
    return std::make_pair(std::move(posStart), std::move(posEnd));
  }

  // Read an annotated node wrapper: [fname, sl, sc, el, ec, desc].
  // Returns the positions; the stream is left positioned at desc.
  Expected<std::pair<Position, Position>> readPositionWrapper() {
    auto len = readArrayHeader();
    if (!len)
      return len.takeError();
    if (*len != 6)
      return make_error<StringError>("expected 6-element annotated node",
                                     inconvertibleErrorCode());
    return readPositionFields();
  }

  // Like readPositionWrapper but the array header was already read as obj.
  Expected<std::pair<Position, Position>>
  readPositionWrapperFrom(const msgpack::Object &obj) {
    if (obj.Kind != msgpack::Type::Array || obj.Length != 6)
      return make_error<StringError>("expected 6-element annotated node",
                                     inconvertibleErrorCode());
    return readPositionFields();
  }

  // Read a tagged value: an array whose first element is an int tag.
  // Returns (tag, remaining_count). For tag-only values (array len=1),
  // remaining_count is 0.
  // Also handles the case where the value is just an int (tagged0).
  Expected<std::pair<int, size_t>> readTag() {
    auto obj = next();
    if (!obj)
      return obj.takeError();
    // tagged0: just an int
    if (obj->Kind == msgpack::Type::Int || obj->Kind == msgpack::Type::UInt) {
      int tag = (obj->Kind == msgpack::Type::Int) ? static_cast<int>(obj->Int)
                                                  : static_cast<int>(obj->UInt);
      return std::make_pair(tag, size_t(0));
    }
    // tagged: array [tag, fields...]
    if (obj->Kind != msgpack::Type::Array)
      return make_error<StringError>("expected tagged value (array or int)",
                                     inconvertibleErrorCode());
    size_t len = obj->Length;
    if (len == 0)
      return make_error<StringError>("empty tagged array",
                                     inconvertibleErrorCode());
    auto tag = readInt();
    if (!tag)
      return tag.takeError();
    return std::make_pair(static_cast<int>(*tag), len - 1);
  }

  bool isNil() {
    // Peek at the next object to check if it's nil.
    // Unfortunately the reader doesn't support peek, so we read and check.
    // This is handled differently -- we call readOptional instead.
    return false;
  }

  // Read an optional value. If Nil, returns nullopt. Otherwise calls f.
  template <typename T, typename F>
  Expected<std::optional<T>> readOptional(F &&f) {
    auto obj = next();
    if (!obj)
      return obj.takeError();
    if (obj->Kind == msgpack::Type::Nil)
      return std::optional<T>(std::nullopt);
    // Put the object back... we can't do that with this reader.
    // Instead, we need to handle the first object in f.
    // This is tricky. Let's use a different approach.
    return make_error<StringError>("readOptional: internal error",
                                   inconvertibleErrorCode());
  }

  // Read an optional that's either Nil or the result of f().
  // The trick: we peek by reading, and if not nil, we know the structure
  // started with that object. For our format, optional values are either
  // Nil or they start with an Array (for tagged values) or other types.
  // Since we can't push back, we pass the first object to a variant of f.

  // Better approach: read the raw object and dispatch.
  Expected<msgpack::Object> peek() {
    return next(); // Can't actually peek, caller must handle.
  }

  // -----------------------------------------------------------------------
  // Typed readers
  // -----------------------------------------------------------------------

  template <typename T, typename F>
  Expected<std::vector<T>> readList(F &&f) {
    auto len = readArrayHeader();
    if (!len)
      return len.takeError();
    std::vector<T> result;
    result.reserve(*len);
    for (size_t i = 0; i < *len; i++) {
      auto elem = f();
      if (!elem)
        return elem.takeError();
      result.push_back(std::move(*elem));
    }
    return result;
  }

  template <typename A, typename B, typename FA, typename FB>
  Expected<std::pair<A, B>> readPair(FA &&fa, FB &&fb) {
    auto len = readArrayHeader();
    if (!len)
      return len.takeError();
    if (*len != 2)
      return make_error<StringError>("expected pair (2-element array)",
                                     inconvertibleErrorCode());
    auto a = fa();
    if (!a)
      return a.takeError();
    auto b = fb();
    if (!b)
      return b.takeError();
    return std::make_pair(std::move(*a), std::move(*b));
  }

public:
  ASTReader(StringRef input) : R(input) {}

  Expected<AST> readAST() {
    // Read header: [1]
    auto hdrLen = readArrayHeader();
    if (!hdrLen)
      return hdrLen.takeError();
    if (*hdrLen != 1)
      return make_error<StringError>("bad header", inconvertibleErrorCode());
    auto ver = readInt();
    if (!ver)
      return ver.takeError();
    if (*ver != 1)
      return make_error<StringError>(formatv("unsupported version {0}", *ver),
                                     inconvertibleErrorCode());

    // Read declarations until EOF.
    AST ast;
    while (true) {
      msgpack::Object obj;
      auto res = R.read(obj);
      if (!res)
        return res.takeError();
      if (!*res)
        break; // EOF
      // obj is the start of a decl (should be an array).
      auto decl = readDeclFrom(obj);
      if (!decl)
        return decl.takeError();
      ast.push_back(std::move(*decl));
    }
    return ast;
  }

private:
  // -----------------------------------------------------------------------
  // Optional: read Nil or value
  // -----------------------------------------------------------------------

  // For optional fields, we read the next object. If Nil, return nullopt.
  // Otherwise it must be the start of the value (an array for tagged, etc.)

  Expected<std::optional<ExprPtr>> readOptExpr() {
    auto obj = next();
    if (!obj)
      return obj.takeError();
    if (obj->Kind == msgpack::Type::Nil)
      return std::optional<ExprPtr>(std::nullopt);
    auto e = readExprFrom(*obj);
    if (!e)
      return e.takeError();
    return std::optional<ExprPtr>(std::move(*e));
  }

  Expected<std::optional<TyPtr>> readOptTy() {
    auto obj = next();
    if (!obj)
      return obj.takeError();
    if (obj->Kind == msgpack::Type::Nil)
      return std::optional<TyPtr>(std::nullopt);
    auto t = readTyFrom(*obj);
    if (!t)
      return t.takeError();
    return std::optional<TyPtr>(std::move(*t));
  }

  Expected<std::optional<StmtPtr>> readOptStmt() {
    auto obj = next();
    if (!obj)
      return obj.takeError();
    if (obj->Kind == msgpack::Type::Nil)
      return std::optional<StmtPtr>(std::nullopt);
    auto s = readStmtFrom(*obj);
    if (!s)
      return s.takeError();
    return std::optional<StmtPtr>(std::move(*s));
  }

  Expected<std::optional<std::string>> readOptString() {
    auto obj = next();
    if (!obj)
      return obj.takeError();
    if (obj->Kind == msgpack::Type::Nil)
      return std::optional<std::string>(std::nullopt);
    if (obj->Kind != msgpack::Type::String)
      return make_error<StringError>("expected string or nil",
                                     inconvertibleErrorCode());
    return std::optional<std::string>(obj->Raw.str());
  }

  // -----------------------------------------------------------------------
  // Tag reading from a pre-read object
  // -----------------------------------------------------------------------

  // When we already read the first object (e.g. in readOptExpr), we need
  // to interpret it as a tag.
  std::pair<int, size_t> tagFromObj(const msgpack::Object &obj) {
    if (obj.Kind == msgpack::Type::Int || obj.Kind == msgpack::Type::UInt) {
      int tag = (obj.Kind == msgpack::Type::Int) ? static_cast<int>(obj.Int)
                                                 : static_cast<int>(obj.UInt);
      return {tag, 0};
    }
    // Must be array
    assert(obj.Kind == msgpack::Type::Array);
    return {-1, obj.Length}; // tag not yet read
  }

  Expected<std::pair<int, size_t>> readTagFrom(const msgpack::Object &obj) {
    if (obj.Kind == msgpack::Type::Int || obj.Kind == msgpack::Type::UInt) {
      int tag = (obj.Kind == msgpack::Type::Int) ? static_cast<int>(obj.Int)
                                                 : static_cast<int>(obj.UInt);
      return std::make_pair(tag, size_t(0));
    }
    if (obj.Kind != msgpack::Type::Array)
      return make_error<StringError>("expected tagged value",
                                     inconvertibleErrorCode());
    size_t len = obj.Length;
    if (len == 0)
      return make_error<StringError>("empty tagged array",
                                     inconvertibleErrorCode());
    auto tag = readInt();
    if (!tag)
      return tag.takeError();
    return std::make_pair(static_cast<int>(*tag), len - 1);
  }

  // -----------------------------------------------------------------------
  // Literals
  // -----------------------------------------------------------------------

  Expected<Literal> readLiteral() {
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    switch (tag) {
    case 0: {
      auto s = readString();
      if (!s)
        return s.takeError();
      return Literal(LitInt{std::move(*s)});
    }
    case 1: {
      auto b = readBool();
      if (!b)
        return b.takeError();
      return Literal(LitBool{*b});
    }
    case 2: {
      auto s = readString();
      if (!s)
        return s.takeError();
      return Literal(LitReal{std::move(*s)});
    }
    case 3: {
      auto s = readString();
      if (!s)
        return s.takeError();
      return Literal(LitBitVector{std::move(*s)});
    }
    case 4: {
      auto s = readString();
      if (!s)
        return s.takeError();
      return Literal(LitString{std::move(*s)});
    }
    case 5: {
      auto s = readString();
      if (!s)
        return s.takeError();
      return Literal(LitLabel{std::move(*s)});
    }
    default:
      return make_error<StringError>(formatv("unknown literal tag {0}", tag),
                                     inconvertibleErrorCode());
    }
  }

  // -----------------------------------------------------------------------
  // Calls
  // -----------------------------------------------------------------------

  Expected<Call> readCall() {
    auto len = readArrayHeader();
    if (!len)
      return len.takeError();
    auto name = readString();
    if (!name)
      return name.takeError();
    auto params = readList<ExprPtr>([&] { return readExpr(); });
    if (!params)
      return params.takeError();
    auto args = readList<ExprPtr>([&] { return readExpr(); });
    if (!args)
      return args.takeError();
    auto ct = readInt();
    if (!ct)
      return ct.takeError();
    return Call{std::move(*name), std::move(*params), std::move(*args),
                static_cast<SubprogramType>(*ct)};
  }

  // -----------------------------------------------------------------------
  // Expressions
  // -----------------------------------------------------------------------

  Expected<ExprPtr> readExpr() {
    auto pos = readPositionWrapper();
    if (!pos)
      return pos.takeError();
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    return readExprWithTag(tag, std::move(pos->first), std::move(pos->second));
  }

  Expected<ExprPtr> readExprFrom(const msgpack::Object &obj) {
    auto pos = readPositionWrapperFrom(obj);
    if (!pos)
      return pos.takeError();
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    return readExprWithTag(tag, std::move(pos->first), std::move(pos->second));
  }

  Expected<ExprPtr> readExprWithTag(int tag, Position posStart,
                                    Position posEnd) {
    auto mk = [&](ExprDesc d) -> ExprPtr {
      return std::make_unique<Expr>(
          Expr{std::move(posStart), std::move(posEnd), std::move(d)});
    };
    switch (tag) {
    case 0: { // E_Literal
      auto lit = readLiteral();
      if (!lit)
        return lit.takeError();
      return mk(ELiteral{std::move(*lit)});
    }
    case 1: { // E_Var
      auto name = readString();
      if (!name)
        return name.takeError();
      return mk(EVar{std::move(*name)});
    }
    case 2: { // E_ATC
      auto e = readExpr();
      if (!e)
        return e.takeError();
      auto t = readTy();
      if (!t)
        return t.takeError();
      return mk(EATC{std::move(*e), std::move(*t)});
    }
    case 3: { // E_Binop
      auto op = readInt();
      if (!op)
        return op.takeError();
      auto l = readExpr();
      if (!l)
        return l.takeError();
      auto r = readExpr();
      if (!r)
        return r.takeError();
      return mk(EBinop{static_cast<BinOp>(*op), std::move(*l), std::move(*r)});
    }
    case 4: { // E_Unop
      auto op = readInt();
      if (!op)
        return op.takeError();
      auto e = readExpr();
      if (!e)
        return e.takeError();
      return mk(EUnop{static_cast<UnOp>(*op), std::move(*e)});
    }
    case 5: { // E_Call
      auto c = readCall();
      if (!c)
        return c.takeError();
      return mk(ECall{std::move(*c)});
    }
    case 6: { // E_Slice
      auto e = readExpr();
      if (!e)
        return e.takeError();
      auto sl = readList<Slice>([&] { return readSlice(); });
      if (!sl)
        return sl.takeError();
      return mk(ESlice{std::move(*e), std::move(*sl)});
    }
    case 7: { // E_Cond
      auto c = readExpr();
      if (!c)
        return c.takeError();
      auto t = readExpr();
      if (!t)
        return t.takeError();
      auto f = readExpr();
      if (!f)
        return f.takeError();
      return mk(ECond{std::move(*c), std::move(*t), std::move(*f)});
    }
    case 8: { // E_GetArray
      auto b = readExpr();
      if (!b)
        return b.takeError();
      auto i = readExpr();
      if (!i)
        return i.takeError();
      return mk(EGetArray{std::move(*b), std::move(*i)});
    }
    case 9: { // E_GetEnumArray
      auto b = readExpr();
      if (!b)
        return b.takeError();
      auto i = readExpr();
      if (!i)
        return i.takeError();
      return mk(EGetEnumArray{std::move(*b), std::move(*i)});
    }
    case 10: { // E_GetField
      auto e = readExpr();
      if (!e)
        return e.takeError();
      auto f = readString();
      if (!f)
        return f.takeError();
      return mk(EGetField{std::move(*e), std::move(*f)});
    }
    case 11: { // E_GetFields
      auto e = readExpr();
      if (!e)
        return e.takeError();
      auto fs = readList<std::string>([&] { return readString(); });
      if (!fs)
        return fs.takeError();
      return mk(EGetFields{std::move(*e), std::move(*fs)});
    }
    case 12: { // E_GetCollectionFields
      auto x = readString();
      if (!x)
        return x.takeError();
      auto fs = readList<std::string>([&] { return readString(); });
      if (!fs)
        return fs.takeError();
      return mk(EGetCollectionFields{std::move(*x), std::move(*fs)});
    }
    case 13: { // E_GetItem
      auto e = readExpr();
      if (!e)
        return e.takeError();
      auto i = readInt();
      if (!i)
        return i.takeError();
      return mk(EGetItem{std::move(*e), static_cast<int>(*i)});
    }
    case 14: { // E_Record
      auto t = readTy();
      if (!t)
        return t.takeError();
      auto fs = readList<std::pair<std::string, ExprPtr>>([&] {
        return readPair<std::string, ExprPtr>([&] { return readString(); },
                                              [&] { return readExpr(); });
      });
      if (!fs)
        return fs.takeError();
      return mk(ERecord{std::move(*t), std::move(*fs)});
    }
    case 15: { // E_Tuple
      auto es = readList<ExprPtr>([&] { return readExpr(); });
      if (!es)
        return es.takeError();
      return mk(ETuple{std::move(*es)});
    }
    case 16: { // E_Array
      auto l = readExpr();
      if (!l)
        return l.takeError();
      auto v = readExpr();
      if (!v)
        return v.takeError();
      return mk(EArray{std::move(*l), std::move(*v)});
    }
    case 17: { // E_EnumArray
      auto en = readString();
      if (!en)
        return en.takeError();
      auto ls = readList<std::string>([&] { return readString(); });
      if (!ls)
        return ls.takeError();
      auto v = readExpr();
      if (!v)
        return v.takeError();
      return mk(EEnumArray{std::move(*en), std::move(*ls), std::move(*v)});
    }
    case 18: { // E_Arbitrary
      auto t = readTy();
      if (!t)
        return t.takeError();
      return mk(EArbitrary{std::move(*t)});
    }
    case 19: { // E_Pattern
      auto e = readExpr();
      if (!e)
        return e.takeError();
      auto p = readPattern();
      if (!p)
        return p.takeError();
      return mk(EPattern{std::move(*e), std::move(*p)});
    }
    default:
      return make_error<StringError>(formatv("unknown expr tag {0}", tag),
                                     inconvertibleErrorCode());
    }
  }

  // -----------------------------------------------------------------------
  // Patterns
  // -----------------------------------------------------------------------

  Expected<PatternPtr> readPattern() {
    auto pos = readPositionWrapper();
    if (!pos)
      return pos.takeError();
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    return readPatternWithTag(tag, std::move(pos->first),
                              std::move(pos->second));
  }

  Expected<PatternPtr> readPatternWithTag(int tag, Position posStart,
                                          Position posEnd) {
    auto mk = [&](PatternDesc d) -> PatternPtr {
      return std::make_unique<Pattern>(
          Pattern{std::move(posStart), std::move(posEnd), std::move(d)});
    };
    switch (tag) {
    case 0:
      return mk(PatAll{});
    case 1: {
      auto ps = readList<PatternPtr>([&] { return readPattern(); });
      if (!ps)
        return ps.takeError();
      return mk(PatAny{std::move(*ps)});
    }
    case 2: {
      auto e = readExpr();
      if (!e)
        return e.takeError();
      return mk(PatGeq{std::move(*e)});
    }
    case 3: {
      auto e = readExpr();
      if (!e)
        return e.takeError();
      return mk(PatLeq{std::move(*e)});
    }
    case 4: {
      auto s = readString();
      if (!s)
        return s.takeError();
      return mk(PatMask{std::move(*s)});
    }
    case 5: {
      auto p = readPattern();
      if (!p)
        return p.takeError();
      return mk(PatNot{std::move(*p)});
    }
    case 6: {
      auto lo = readExpr();
      if (!lo)
        return lo.takeError();
      auto hi = readExpr();
      if (!hi)
        return hi.takeError();
      return mk(PatRange{std::move(*lo), std::move(*hi)});
    }
    case 7: {
      auto e = readExpr();
      if (!e)
        return e.takeError();
      return mk(PatSingle{std::move(*e)});
    }
    case 8: {
      auto ps = readList<PatternPtr>([&] { return readPattern(); });
      if (!ps)
        return ps.takeError();
      return mk(PatTuple{std::move(*ps)});
    }
    default:
      return make_error<StringError>(formatv("unknown pattern tag {0}", tag),
                                     inconvertibleErrorCode());
    }
  }

  // -----------------------------------------------------------------------
  // Slices
  // -----------------------------------------------------------------------

  Expected<Slice> readSlice() {
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    switch (tag) {
    case 0: {
      auto e = readExpr();
      if (!e)
        return e.takeError();
      return Slice(SliceSingle{std::move(*e)});
    }
    case 1: {
      auto a = readExpr();
      if (!a)
        return a.takeError();
      auto b = readExpr();
      if (!b)
        return b.takeError();
      return Slice(SliceRange{std::move(*a), std::move(*b)});
    }
    case 2: {
      auto a = readExpr();
      if (!a)
        return a.takeError();
      auto b = readExpr();
      if (!b)
        return b.takeError();
      return Slice(SliceLength{std::move(*a), std::move(*b)});
    }
    case 3: {
      auto a = readExpr();
      if (!a)
        return a.takeError();
      auto b = readExpr();
      if (!b)
        return b.takeError();
      return Slice(SliceStar{std::move(*a), std::move(*b)});
    }
    default:
      return make_error<StringError>(formatv("unknown slice tag {0}", tag),
                                     inconvertibleErrorCode());
    }
  }

  // -----------------------------------------------------------------------
  // Types
  // -----------------------------------------------------------------------

  Expected<TyPtr> readTy() {
    auto pos = readPositionWrapper();
    if (!pos)
      return pos.takeError();
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    return readTyWithTag(tag, std::move(pos->first), std::move(pos->second));
  }

  Expected<TyPtr> readTyFrom(const msgpack::Object &obj) {
    auto pos = readPositionWrapperFrom(obj);
    if (!pos)
      return pos.takeError();
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    return readTyWithTag(tag, std::move(pos->first), std::move(pos->second));
  }

  Expected<TyPtr> readTyWithTag(int tag, Position posStart, Position posEnd) {
    auto mk = [&](TypeDesc d) -> TyPtr {
      return std::make_unique<Ty>(
          Ty{std::move(posStart), std::move(posEnd), std::move(d)});
    };
    switch (tag) {
    case 0: { // T_Int
      auto ck = readConstraintKind();
      if (!ck)
        return ck.takeError();
      return mk(TInt{std::move(*ck)});
    }
    case 1: { // T_Bits
      auto w = readExpr();
      if (!w)
        return w.takeError();
      auto fs = readList<BitField>([&] { return readBitField(); });
      if (!fs)
        return fs.takeError();
      return mk(TBits{std::move(*w), std::move(*fs)});
    }
    case 2:
      return mk(TReal{});
    case 3:
      return mk(TString{});
    case 4:
      return mk(TBool{});
    case 5: { // T_Enum
      auto ls = readList<std::string>([&] { return readString(); });
      if (!ls)
        return ls.takeError();
      return mk(TEnum{std::move(*ls)});
    }
    case 6: { // T_Tuple
      auto ts = readList<TyPtr>([&] { return readTy(); });
      if (!ts)
        return ts.takeError();
      return mk(TTuple{std::move(*ts)});
    }
    case 7: { // T_Array
      auto idx = readArrayIndex();
      if (!idx)
        return idx.takeError();
      auto t = readTy();
      if (!t)
        return t.takeError();
      return mk(TArray{std::move(*idx), std::move(*t)});
    }
    case 8: { // T_Record
      auto fs = readFieldList();
      if (!fs)
        return fs.takeError();
      return mk(TRecord{std::move(*fs)});
    }
    case 9: { // T_Exception
      auto fs = readFieldList();
      if (!fs)
        return fs.takeError();
      return mk(TException{std::move(*fs)});
    }
    case 10: { // T_Collection
      auto fs = readFieldList();
      if (!fs)
        return fs.takeError();
      return mk(TCollection{std::move(*fs)});
    }
    case 11: { // T_Named
      auto n = readString();
      if (!n)
        return n.takeError();
      return mk(TNamed{std::move(*n)});
    }
    default:
      return make_error<StringError>(formatv("unknown type tag {0}", tag),
                                     inconvertibleErrorCode());
    }
  }

  Expected<std::vector<Field>> readFieldList() {
    return readList<Field>([&]() -> Expected<Field> {
      return readPair<std::string, TyPtr>([&] { return readString(); },
                                          [&] { return readTy(); });
    });
  }

  Expected<ConstraintKind> readConstraintKind() {
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    switch (tag) {
    case 0:
      return ConstraintKind(CKUnConstrained{});
    case 1: {
      auto cs = readList<IntConstraint>([&] { return readIntConstraint(); });
      if (!cs)
        return cs.takeError();
      auto pl = readInt();
      if (!pl)
        return pl.takeError();
      PrecisionLoss ploss =
          (*pl == 0) ? PrecisionLoss::Full : PrecisionLoss::Lost;
      return ConstraintKind(CKWellConstrained{std::move(*cs), ploss});
    }
    case 2:
      return ConstraintKind(CKPendingConstrained{});
    case 3: {
      auto s = readString();
      if (!s)
        return s.takeError();
      return ConstraintKind(CKParameterized{std::move(*s)});
    }
    default:
      return make_error<StringError>(
          formatv("unknown constraint_kind tag {0}", tag),
          inconvertibleErrorCode());
    }
  }

  Expected<IntConstraint> readIntConstraint() {
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    switch (tag) {
    case 0: {
      auto e = readExpr();
      if (!e)
        return e.takeError();
      return IntConstraint(IntConstraintExact{std::move(*e)});
    }
    case 1: {
      auto lo = readExpr();
      if (!lo)
        return lo.takeError();
      auto hi = readExpr();
      if (!hi)
        return hi.takeError();
      return IntConstraint(IntConstraintRange{std::move(*lo), std::move(*hi)});
    }
    default:
      return make_error<StringError>(
          formatv("unknown int_constraint tag {0}", tag),
          inconvertibleErrorCode());
    }
  }

  Expected<BitField> readBitField() {
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    switch (tag) {
    case 0: {
      auto name = readString();
      if (!name)
        return name.takeError();
      auto sl = readList<Slice>([&] { return readSlice(); });
      if (!sl)
        return sl.takeError();
      return BitField{
          BitField::Simple, std::move(*name), std::move(*sl), {}, nullptr};
    }
    case 1: {
      auto name = readString();
      if (!name)
        return name.takeError();
      auto sl = readList<Slice>([&] { return readSlice(); });
      if (!sl)
        return sl.takeError();
      auto nested = readList<BitField>([&] { return readBitField(); });
      if (!nested)
        return nested.takeError();
      return BitField{BitField::Nested, std::move(*name), std::move(*sl),
                      std::move(*nested), nullptr};
    }
    case 2: {
      auto name = readString();
      if (!name)
        return name.takeError();
      auto sl = readList<Slice>([&] { return readSlice(); });
      if (!sl)
        return sl.takeError();
      auto t = readTy();
      if (!t)
        return t.takeError();
      return BitField{
          BitField::Type, std::move(*name), std::move(*sl), {}, std::move(*t)};
    }
    default:
      return make_error<StringError>(formatv("unknown bitfield tag {0}", tag),
                                     inconvertibleErrorCode());
    }
  }

  Expected<ArrayIndex> readArrayIndex() {
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    switch (tag) {
    case 0: {
      auto e = readExpr();
      if (!e)
        return e.takeError();
      return ArrayIndex(ArrayLengthExpr{std::move(*e)});
    }
    case 1: {
      auto name = readString();
      if (!name)
        return name.takeError();
      auto ls = readList<std::string>([&] { return readString(); });
      if (!ls)
        return ls.takeError();
      return ArrayIndex(ArrayLengthEnum{std::move(*name), std::move(*ls)});
    }
    default:
      return make_error<StringError>(
          formatv("unknown array_index tag {0}", tag),
          inconvertibleErrorCode());
    }
  }

  // -----------------------------------------------------------------------
  // L-expressions
  // -----------------------------------------------------------------------

  Expected<LExprPtr> readLExpr() {
    auto pos = readPositionWrapper();
    if (!pos)
      return pos.takeError();
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    auto mk = [&](LExprDesc d) -> LExprPtr {
      return std::make_unique<LExpr>(
          LExpr{std::move(pos->first), std::move(pos->second), std::move(d)});
    };
    switch (tag) {
    case 0:
      return mk(LEDiscard{});
    case 1: {
      auto s = readString();
      if (!s)
        return s.takeError();
      return mk(LEVar{std::move(*s)});
    }
    case 2: {
      auto le = readLExpr();
      if (!le)
        return le.takeError();
      auto sl = readList<Slice>([&] { return readSlice(); });
      if (!sl)
        return sl.takeError();
      return mk(LESlice{std::move(*le), std::move(*sl)});
    }
    case 3: {
      auto le = readLExpr();
      if (!le)
        return le.takeError();
      auto e = readExpr();
      if (!e)
        return e.takeError();
      return mk(LESetArray{std::move(*le), std::move(*e)});
    }
    case 4: {
      auto le = readLExpr();
      if (!le)
        return le.takeError();
      auto e = readExpr();
      if (!e)
        return e.takeError();
      return mk(LESetEnumArray{std::move(*le), std::move(*e)});
    }
    case 5: {
      auto le = readLExpr();
      if (!le)
        return le.takeError();
      auto f = readString();
      if (!f)
        return f.takeError();
      return mk(LESetField{std::move(*le), std::move(*f)});
    }
    case 6: {
      auto le = readLExpr();
      if (!le)
        return le.takeError();
      auto fs = readList<std::string>([&] { return readString(); });
      if (!fs)
        return fs.takeError();
      auto sl =
          readList<std::pair<int, int>>([&]() -> Expected<std::pair<int, int>> {
            return readPair<int, int>(
                [&]() -> Expected<int> {
                  auto v = readInt();
                  if (!v)
                    return v.takeError();
                  return static_cast<int>(*v);
                },
                [&]() -> Expected<int> {
                  auto v = readInt();
                  if (!v)
                    return v.takeError();
                  return static_cast<int>(*v);
                });
          });
      if (!sl)
        return sl.takeError();
      return mk(LESetFields{std::move(*le), std::move(*fs), std::move(*sl)});
    }
    case 7: {
      auto x = readString();
      if (!x)
        return x.takeError();
      auto fs = readList<std::string>([&] { return readString(); });
      if (!fs)
        return fs.takeError();
      auto sl =
          readList<std::pair<int, int>>([&]() -> Expected<std::pair<int, int>> {
            return readPair<int, int>(
                [&]() -> Expected<int> {
                  auto v = readInt();
                  if (!v)
                    return v.takeError();
                  return static_cast<int>(*v);
                },
                [&]() -> Expected<int> {
                  auto v = readInt();
                  if (!v)
                    return v.takeError();
                  return static_cast<int>(*v);
                });
          });
      if (!sl)
        return sl.takeError();
      return mk(
          LESetCollectionFields{std::move(*x), std::move(*fs), std::move(*sl)});
    }
    case 8: {
      auto les = readList<LExprPtr>([&] { return readLExpr(); });
      if (!les)
        return les.takeError();
      return mk(LEDestructuring{std::move(*les)});
    }
    default:
      return make_error<StringError>(formatv("unknown lexpr tag {0}", tag),
                                     inconvertibleErrorCode());
    }
  }

  // -----------------------------------------------------------------------
  // Statements
  // -----------------------------------------------------------------------

  Expected<StmtPtr> readStmt() {
    auto pos = readPositionWrapper();
    if (!pos)
      return pos.takeError();
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    return readStmtWithTag(tag, std::move(pos->first), std::move(pos->second));
  }

  Expected<StmtPtr> readStmtFrom(const msgpack::Object &obj) {
    auto pos = readPositionWrapperFrom(obj);
    if (!pos)
      return pos.takeError();
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    return readStmtWithTag(tag, std::move(pos->first), std::move(pos->second));
  }

  Expected<StmtPtr> readStmtWithTag(int tag, Position posStart,
                                    Position posEnd) {
    auto mk = [&](StmtDesc d) -> StmtPtr {
      return std::make_unique<Stmt>(
          Stmt{std::move(posStart), std::move(posEnd), std::move(d)});
    };
    switch (tag) {
    case 0:
      return mk(SPass{});
    case 1: {
      auto s1 = readStmt();
      if (!s1)
        return s1.takeError();
      auto s2 = readStmt();
      if (!s2)
        return s2.takeError();
      return mk(SSeq{std::move(*s1), std::move(*s2)});
    }
    case 2: { // S_Decl
      auto kw = readInt();
      if (!kw)
        return kw.takeError();
      auto item = readLocalDeclItem();
      if (!item)
        return item.takeError();
      auto ty = readOptTy();
      if (!ty)
        return ty.takeError();
      auto init = readOptExpr();
      if (!init)
        return init.takeError();
      return mk(SDecl{static_cast<DeclKeyword>(*kw), std::move(*item),
                      std::move(*ty), std::move(*init)});
    }
    case 3: { // S_Assign
      auto le = readLExpr();
      if (!le)
        return le.takeError();
      auto e = readExpr();
      if (!e)
        return e.takeError();
      return mk(SAssign{std::move(*le), std::move(*e)});
    }
    case 4: { // S_Call
      auto c = readCall();
      if (!c)
        return c.takeError();
      return mk(SCall{std::move(*c)});
    }
    case 5: { // S_Return
      auto e = readOptExpr();
      if (!e)
        return e.takeError();
      return mk(SReturn{std::move(*e)});
    }
    case 6: { // S_Cond
      auto c = readExpr();
      if (!c)
        return c.takeError();
      auto t = readStmt();
      if (!t)
        return t.takeError();
      auto f = readStmt();
      if (!f)
        return f.takeError();
      return mk(SCond{std::move(*c), std::move(*t), std::move(*f)});
    }
    case 7: { // S_Assert
      auto e = readExpr();
      if (!e)
        return e.takeError();
      return mk(SAssert{std::move(*e)});
    }
    case 8: { // S_For
      auto idx = readString();
      if (!idx)
        return idx.takeError();
      auto start = readExpr();
      if (!start)
        return start.takeError();
      auto dir = readInt();
      if (!dir)
        return dir.takeError();
      auto end = readExpr();
      if (!end)
        return end.takeError();
      auto body = readStmt();
      if (!body)
        return body.takeError();
      auto limit = readOptExpr();
      if (!limit)
        return limit.takeError();
      return mk(SFor{std::move(*idx), std::move(*start),
                     (*dir == 0) ? ForDirection::Up : ForDirection::Down,
                     std::move(*end), std::move(*body), std::move(*limit)});
    }
    case 9: { // S_While
      auto c = readExpr();
      if (!c)
        return c.takeError();
      auto lim = readOptExpr();
      if (!lim)
        return lim.takeError();
      auto body = readStmt();
      if (!body)
        return body.takeError();
      return mk(SWhile{std::move(*c), std::move(*lim), std::move(*body)});
    }
    case 10: { // S_Repeat
      auto body = readStmt();
      if (!body)
        return body.takeError();
      auto c = readExpr();
      if (!c)
        return c.takeError();
      auto lim = readOptExpr();
      if (!lim)
        return lim.takeError();
      return mk(SRepeat{std::move(*body), std::move(*c), std::move(*lim)});
    }
    case 11: { // S_Throw
      auto e = readExpr();
      if (!e)
        return e.takeError();
      auto t = readOptTy();
      if (!t)
        return t.takeError();
      return mk(SThrow{std::move(*e), std::move(*t)});
    }
    case 12: { // S_Try
      auto body = readStmt();
      if (!body)
        return body.takeError();
      auto catchers = readList<Catcher>([&] { return readCatcher(); });
      if (!catchers)
        return catchers.takeError();
      auto otherwise = readOptStmt();
      if (!otherwise)
        return otherwise.takeError();
      return mk(
          STry{std::move(*body), std::move(*catchers), std::move(*otherwise)});
    }
    case 13: { // S_Print
      auto args = readList<ExprPtr>([&] { return readExpr(); });
      if (!args)
        return args.takeError();
      auto nl = readBool();
      if (!nl)
        return nl.takeError();
      auto dbg = readBool();
      if (!dbg)
        return dbg.takeError();
      return mk(SPrint{std::move(*args), *nl, *dbg});
    }
    case 14:
      return mk(SUnreachable{});
    case 15: { // S_Pragma
      auto name = readString();
      if (!name)
        return name.takeError();
      auto es = readList<ExprPtr>([&] { return readExpr(); });
      if (!es)
        return es.takeError();
      return mk(SPragma{std::move(*name), std::move(*es)});
    }
    default:
      return make_error<StringError>(formatv("unknown stmt tag {0}", tag),
                                     inconvertibleErrorCode());
    }
  }

  Expected<LocalDeclItem> readLocalDeclItem() {
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    switch (tag) {
    case 0: {
      auto s = readString();
      if (!s)
        return s.takeError();
      return LocalDeclItem(LDIVar{std::move(*s)});
    }
    case 1: {
      auto ns = readList<std::string>([&] { return readString(); });
      if (!ns)
        return ns.takeError();
      return LocalDeclItem(LDITuple{std::move(*ns)});
    }
    default:
      return make_error<StringError>(
          formatv("unknown local_decl_item tag {0}", tag),
          inconvertibleErrorCode());
    }
  }

  Expected<Catcher> readCatcher() {
    auto len = readArrayHeader();
    if (!len)
      return len.takeError();
    auto name = readOptString();
    if (!name)
      return name.takeError();
    auto t = readTy();
    if (!t)
      return t.takeError();
    auto s = readStmt();
    if (!s)
      return s.takeError();
    return Catcher{std::move(*name), std::move(*t), std::move(*s)};
  }

  // -----------------------------------------------------------------------
  // Top-level declarations
  // -----------------------------------------------------------------------

  Expected<SubprogramBody> readSubprogramBody() {
    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;
    switch (tag) {
    case 0: {
      auto s = readStmt();
      if (!s)
        return s.takeError();
      return SubprogramBody(SubprogramBodyASL{std::move(*s)});
    }
    case 1: {
      auto b = readBool();
      if (!b)
        return b.takeError();
      return SubprogramBody(SubprogramBodyPrimitive{*b});
    }
    default:
      return make_error<StringError>(formatv("unknown body tag {0}", tag),
                                     inconvertibleErrorCode());
    }
  }

  Expected<Decl> readDeclFrom(const msgpack::Object &obj) {
    auto pos = readPositionWrapperFrom(obj);
    if (!pos)
      return pos.takeError();
    auto posStartEnd = std::move(*pos);
    auto posStart = std::move(posStartEnd.first);
    auto posEnd = std::move(posStartEnd.second);

    auto tag_info = readTag();
    if (!tag_info)
      return tag_info.takeError();
    auto [tag, n] = *tag_info;

    auto mkDecl = [&](DeclDesc d) -> Decl {
      return Decl{std::move(posStart), std::move(posEnd), std::move(d)};
    };

    switch (tag) {
    case 0: { // D_Func
      auto name = readString();
      if (!name)
        return name.takeError();
      auto params = readList<std::pair<std::string, std::optional<TyPtr>>>(
          [&]() -> Expected<std::pair<std::string, std::optional<TyPtr>>> {
            auto len = readArrayHeader();
            if (!len)
              return len.takeError();
            auto s = readString();
            if (!s)
              return s.takeError();
            auto t = readOptTy();
            if (!t)
              return t.takeError();
            return std::make_pair(std::move(*s), std::move(*t));
          });
      if (!params)
        return params.takeError();
      auto args = readList<std::pair<std::string, TyPtr>>(
          [&]() -> Expected<std::pair<std::string, TyPtr>> {
            return readPair<std::string, TyPtr>([&] { return readString(); },
                                                [&] { return readTy(); });
          });
      if (!args)
        return args.takeError();
      auto body = readSubprogramBody();
      if (!body)
        return body.takeError();
      auto retTy = readOptTy();
      if (!retTy)
        return retTy.takeError();
      auto st = readInt();
      if (!st)
        return st.takeError();
      auto rl = readOptExpr();
      if (!rl)
        return rl.takeError();

      // qualifier: optional int
      std::optional<FuncQualifier> qual;
      {
        auto obj = next();
        if (!obj)
          return obj.takeError();
        if (obj->Kind != msgpack::Type::Nil) {
          if (obj->Kind == msgpack::Type::Int)
            qual = static_cast<FuncQualifier>(obj->Int);
          else if (obj->Kind == msgpack::Type::UInt)
            qual = static_cast<FuncQualifier>(obj->UInt);
        }
      }

      // override: optional int
      std::optional<OverrideInfo> ovr;
      {
        auto obj = next();
        if (!obj)
          return obj.takeError();
        if (obj->Kind != msgpack::Type::Nil) {
          if (obj->Kind == msgpack::Type::Int)
            ovr = static_cast<OverrideInfo>(obj->Int);
          else if (obj->Kind == msgpack::Type::UInt)
            ovr = static_cast<OverrideInfo>(obj->UInt);
        }
      }

      auto builtin = readBool();
      if (!builtin)
        return builtin.takeError();

      return mkDecl(Func{std::move(*name), std::move(*params), std::move(*args),
                         std::move(*body), std::move(*retTy),
                         static_cast<SubprogramType>(*st), std::move(*rl), qual,
                         ovr, *builtin});
    }
    case 1: { // D_GlobalStorage
      auto kw = readInt();
      if (!kw)
        return kw.takeError();
      auto name = readString();
      if (!name)
        return name.takeError();
      auto ty = readOptTy();
      if (!ty)
        return ty.takeError();
      auto init = readOptExpr();
      if (!init)
        return init.takeError();
      return mkDecl(GlobalStorage{static_cast<GlobalDeclKeyword>(*kw),
                                  std::move(*name), std::move(*ty),
                                  std::move(*init)});
    }
    case 2: { // D_TypeDecl
      auto name = readString();
      if (!name)
        return name.takeError();
      auto ty = readTy();
      if (!ty)
        return ty.takeError();
      // subtype: optional (string, field list)
      auto obj = next();
      if (!obj)
        return obj.takeError();
      std::optional<std::pair<std::string, std::vector<Field>>> subtype;
      if (obj->Kind != msgpack::Type::Nil) {
        // It's an array [string, field_list]
        // The array header was already read as obj
        if (obj->Kind != msgpack::Type::Array || obj->Length != 2)
          return make_error<StringError>("bad TypeDecl subtype",
                                         inconvertibleErrorCode());
        auto sname = readString();
        if (!sname)
          return sname.takeError();
        auto fields = readFieldList();
        if (!fields)
          return fields.takeError();
        subtype = std::make_pair(std::move(*sname), std::move(*fields));
      }
      return mkDecl(
          TypeDecl{std::move(*name), std::move(*ty), std::move(subtype)});
    }
    case 3: { // D_Pragma
      auto name = readString();
      if (!name)
        return name.takeError();
      auto es = readList<ExprPtr>([&] { return readExpr(); });
      if (!es)
        return es.takeError();
      return mkDecl(ast::Pragma{std::move(*name), std::move(*es)});
    }
    default:
      return make_error<StringError>(formatv("unknown decl tag {0}", tag),
                                     inconvertibleErrorCode());
    }
  }
};

} // anonymous namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

Expected<ast::AST> slkit::readMsgPackAST(StringRef filename) {
  auto bufOrErr = MemoryBuffer::getFile(filename);
  if (!bufOrErr)
    return errorCodeToError(bufOrErr.getError());
  return readMsgPackAST((*bufOrErr)->getMemBufferRef());
}

Expected<ast::AST> slkit::readMsgPackAST(MemoryBufferRef buffer) {
  ASTReader reader(buffer.getBuffer());
  return reader.readAST();
}
