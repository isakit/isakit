//===- Printer.cpp - Printers for ASL ASTs --------------------------------===//
//
// The serialized printer follows Serialize.ml of herdtools7 exactly, so that
// its output can be compared with `aslref --serialize-typed`.
//
//===----------------------------------------------------------------------===//

#include "isakit/ASL/Printer.h"

#include "llvm/Support/Casting.h"

using namespace isakit::asl;
using llvm::ArrayRef;
using llvm::cast;
using llvm::StringRef;

namespace {

StringRef binopName(Binop op) {
  static const char *const names[] = {
      "AND", "BAND", "BEQ", "BOR", "DIV",       "DIVRM",      "XOR",
      "EQ",  "GT",   "GE",  "IMPL", "LT",       "LE",         "MOD",
      "SUB", "MUL",  "NE",  "OR",  "ADD",       "POW",        "RDIV",
      "SHL", "SHR",  "BV_CONCAT",  "STR_CONCAT", "BIC"};
  return names[static_cast<unsigned>(op)];
}

StringRef unopName(Unop op) {
  static const char *const names[] = {"BNOT", "NEG", "NOT"};
  return names[static_cast<unsigned>(op)];
}

StringRef subprogramTypeName(SubprogramType type) {
  static const char *const names[] = {"ST_Procedure", "ST_Function",
                                      "ST_Getter", "ST_Setter"};
  return names[static_cast<unsigned>(type)];
}

class SerializedPrinter {
public:
  SerializedPrinter(llvm::raw_ostream &os, const Program &program,
                    PrintOptions options)
      : os(os), program(program), options(options) {}

  void print() {
    os << "let open AST in let annot = ASTUtils.add_dummy_pos in ";
    list(program.getDecls(), [&](const Decl *d) { decl(d); });
    os << "\n";
  }

private:
  llvm::raw_ostream &os;
  const Program &program;
  PrintOptions options;

  void location(const Location &loc) {
    if (!loc.isKnown()) {
      os << "?";
      return;
    }
    os << program.getFiles()[loc.file] << ":" << loc.startLine << ":"
       << loc.startCol << "-" << loc.endLine << ":" << loc.endCol;
  }

  /// Opens an annotated node.
  void open(const Location &loc) {
    if (!options.annotate) {
      os << "annot (";
      return;
    }
    os << "annot[";
    location(loc);
    os << "] (";
  }

  /// Opens an annotated node that carries a type.
  void open(const Location &loc, const Type *t) {
    if (!options.annotate) {
      os << "annot (";
      return;
    }
    os << "annot[";
    location(loc);
    os << "; ";
    if (t)
      type(t);
    else
      os << "?";
    os << "] (";
  }

  /// Prints a string with the escapes of the OCaml %S conversion.
  void string(StringRef s) {
    os << '"';
    for (unsigned char c : s) {
      switch (c) {
      case '"':
        os << "\\\"";
        break;
      case '\\':
        os << "\\\\";
        break;
      case '\n':
        os << "\\n";
        break;
      case '\t':
        os << "\\t";
        break;
      case '\r':
        os << "\\r";
        break;
      case '\b':
        os << "\\b";
        break;
      default:
        if (c >= ' ' && c <= '~')
          os << c;
        else
          os << '\\' << char('0' + c / 100) << char('0' + c / 10 % 10)
             << char('0' + c % 10);
      }
    }
    os << '"';
  }

  void boolean(bool b) { os << (b ? "true" : "false"); }

  template <typename T, typename F> void list(ArrayRef<T> elements, F print) {
    if (elements.empty()) {
      os << "[]";
      return;
    }
    os << "[";
    for (size_t i = 0; i < elements.size(); ++i) {
      if (i)
        os << "; ";
      print(elements[i]);
    }
    os << "]";
  }

  void strings(ArrayRef<StringRef> elements) {
    list(elements, [&](StringRef s) { string(s); });
  }

  template <typename T, typename F> void option(const T &value, F print) {
    if (!value) {
      os << "None";
      return;
    }
    os << "Some (";
    print(value);
    os << ")";
  }

  void literal(const Literal &l) {
    switch (l.kind) {
    case Literal::Kind::Int:
      os << "L_Int (Z.of_string \"" << l.text << "\")";
      return;
    case Literal::Kind::Bool:
      os << "L_Bool ";
      boolean(l.boolValue);
      return;
    case Literal::Kind::Real:
      os << "L_Real (Q.of_string \"" << l.text << "\")";
      return;
    case Literal::Kind::BitVector:
      os << "L_BitVector (Bitvector.of_string \"'" << l.text << "'\")";
      return;
    case Literal::Kind::String:
      os << "L_String ";
      string(l.text);
      return;
    case Literal::Kind::Label:
      os << "L_Label ";
      string(l.text);
      return;
    }
  }

  void exprs(ArrayRef<Expr *> elements) {
    list(elements, [&](const Expr *e) { expr(e); });
  }

  void callFields(const Call &call) {
    os << "{name=";
    string(call.name);
    os << "; args=";
    exprs(call.args);
    os << "; params=";
    exprs(call.params);
    os << "; call_type=" << subprogramTypeName(call.callType) << "}";
  }

  void slice(const Slice &s) {
    switch (s.kind) {
    case Slice::Kind::Single:
      os << "Slice_Single (";
      expr(s.first);
      os << ")";
      return;
    case Slice::Kind::Range:
      os << "Slice_Range (";
      break;
    case Slice::Kind::Length:
      os << "Slice_Length (";
      break;
    case Slice::Kind::Star:
      os << "Slice_Star (";
      break;
    }
    expr(s.first);
    os << ", ";
    expr(s.second);
    os << ")";
  }

  void slices(ArrayRef<Slice> elements) {
    list(elements, [&](const Slice &s) { slice(s); });
  }

  void pattern(const Pattern &p) {
    open(p.loc);
    switch (p.kind) {
    case Pattern::Kind::All:
      os << "Pattern_All";
      break;
    case Pattern::Kind::Geq:
      os << "Pattern_Geq (";
      expr(p.first);
      os << ")";
      break;
    case Pattern::Kind::Leq:
      os << "Pattern_Leq (";
      expr(p.first);
      os << ")";
      break;
    case Pattern::Kind::Mask:
      os << "Pattern_Mask (Bitvector.mask_of_string \"\"'" << p.mask
         << "'\"\")";
      break;
    case Pattern::Kind::Range:
      os << "Pattern_Range (";
      expr(p.first);
      os << ", ";
      expr(p.second);
      os << ")";
      break;
    case Pattern::Kind::Single:
      os << "Pattern_Single (";
      expr(p.first);
      os << ")";
      break;
    }
    os << ")";
  }

  void expr(const Expr *e) {
    open(e->loc, e->type);
    switch (e->kind) {
    case Expr::Kind::Literal:
      os << "E_Literal (";
      literal(cast<LiteralExpr>(e)->value);
      os << ")";
      break;
    case Expr::Kind::Var:
      os << "E_Var ";
      string(cast<VarExpr>(e)->name);
      break;
    case Expr::Kind::ATC: {
      auto *atc = cast<ATCExpr>(e);
      os << "E_ATC (";
      expr(atc->operand);
      os << ", ";
      type(atc->target);
      os << ")";
      break;
    }
    case Expr::Kind::Binop: {
      auto *b = cast<BinopExpr>(e);
      os << "E_Binop (" << binopName(b->op) << ", ";
      expr(b->lhs);
      os << ", ";
      expr(b->rhs);
      os << ")";
      break;
    }
    case Expr::Kind::Unop: {
      auto *u = cast<UnopExpr>(e);
      os << "E_Unop (" << unopName(u->op) << ", ";
      expr(u->operand);
      os << ")";
      break;
    }
    case Expr::Kind::Call:
      os << "E_Call ";
      callFields(cast<CallExpr>(e)->call);
      break;
    case Expr::Kind::Slice: {
      auto *s = cast<SliceExpr>(e);
      os << "E_Slice (";
      expr(s->base);
      os << ", ";
      slices(s->slices);
      os << ")";
      break;
    }
    case Expr::Kind::Cond: {
      auto *c = cast<CondExpr>(e);
      os << "E_Cond (";
      expr(c->cond);
      os << ", ";
      expr(c->thenExpr);
      os << ", ";
      expr(c->elseExpr);
      os << ")";
      break;
    }
    case Expr::Kind::GetArray: {
      auto *g = cast<GetArrayExpr>(e);
      os << "E_GetArray (";
      expr(g->base);
      os << ", ";
      expr(g->index);
      os << ")";
      break;
    }
    case Expr::Kind::GetField: {
      auto *g = cast<GetFieldExpr>(e);
      os << "E_GetField (";
      expr(g->base);
      os << ", ";
      string(g->field);
      os << ")";
      break;
    }
    case Expr::Kind::GetFields: {
      auto *g = cast<GetFieldsExpr>(e);
      os << "E_GetFields (";
      expr(g->base);
      os << ", ";
      strings(g->fields);
      os << ")";
      break;
    }
    case Expr::Kind::GetCollectionFields: {
      auto *g = cast<GetCollectionFieldsExpr>(e);
      os << "E_GetCollectionFields (";
      string(g->collection);
      os << ", ";
      strings(g->fields);
      os << ")";
      break;
    }
    case Expr::Kind::GetItem: {
      auto *g = cast<GetItemExpr>(e);
      os << "E_GetItem (";
      expr(g->base);
      os << ", " << g->index << ")";
      break;
    }
    case Expr::Kind::Record: {
      auto *r = cast<RecordExpr>(e);
      os << "E_Record (";
      type(r->recordType);
      os << ", ";
      list(r->fields, [&](const FieldInit &f) {
        os << "(";
        string(f.name);
        os << ", ";
        expr(f.value);
        os << ")";
      });
      os << ")";
      break;
    }
    case Expr::Kind::Tuple:
      os << "E_Tuple ";
      exprs(cast<TupleExpr>(e)->elements);
      break;
    case Expr::Kind::Array: {
      auto *a = cast<ArrayExpr>(e);
      os << "E_Array { length=(";
      expr(a->length);
      os << "); value=(";
      expr(a->value);
      os << ") }";
      break;
    }
    case Expr::Kind::Arbitrary:
      os << "E_Arbitrary (";
      type(cast<ArbitraryExpr>(e)->valueType);
      os << ")";
      break;
    case Expr::Kind::Pattern: {
      auto *p = cast<PatternExpr>(e);
      os << "E_Pattern (";
      expr(p->subject);
      os << ", (";
      list(p->patterns, [&](const Pattern &q) { pattern(q); });
      os << "," << (p->negative ? "Negative" : "Positive") << "))";
      break;
    }
    }
    os << ")";
  }

  void bitfield(const BitField &f) {
    switch (f.kind) {
    case BitField::Kind::Simple:
      os << "BitField_Simple (";
      break;
    case BitField::Kind::Nested:
      os << "BitField_Nested (";
      break;
    case BitField::Kind::Typed:
      os << "BitField_Type (";
      break;
    }
    string(f.name);
    os << ", ";
    slices(f.slices);
    if (f.kind == BitField::Kind::Nested) {
      os << ", ";
      list(f.nested, [&](const BitField &n) { bitfield(n); });
    } else if (f.kind == BitField::Kind::Typed) {
      os << ", ";
      type(f.type);
    }
    os << ")";
  }

  void fields(ArrayRef<Field> elements) {
    list(elements, [&](const Field &f) {
      os << "(";
      string(f.name);
      os << ", ";
      type(f.type);
      os << ")";
    });
  }

  void type(const Type *t) {
    os << "annot (";
    switch (t->kind) {
    case Type::Kind::Int: {
      auto *i = cast<IntType>(t);
      os << "T_Int (";
      switch (i->constraintKind) {
      case IntType::ConstraintKind::Unconstrained:
        os << "UnConstrained";
        break;
      case IntType::ConstraintKind::WellConstrained:
        os << "WellConstrained (";
        list(i->constraints, [&](const IntConstraint &c) {
          if (c.isRange) {
            os << "Constraint_Range (";
            expr(c.low);
            os << ", ";
            expr(c.high);
          } else {
            os << "Constraint_Exact (";
            expr(c.low);
          }
          os << ")";
        });
        os << ", " << (i->precisionLost ? "PrecisionLost []" : "PrecisionFull")
           << ")";
        break;
      case IntType::ConstraintKind::Pending:
        os << "PendingConstrained";
        break;
      case IntType::ConstraintKind::Parameterized:
        os << "Parameterized ";
        string(i->parameter);
        break;
      }
      os << ")";
      break;
    }
    case Type::Kind::Bits: {
      auto *b = cast<BitsType>(t);
      os << "T_Bits (";
      expr(b->width);
      os << ", ";
      list(b->bitfields, [&](const BitField &f) { bitfield(f); });
      os << ")";
      break;
    }
    case Type::Kind::Real:
      os << "T_Real";
      break;
    case Type::Kind::String:
      os << "T_String";
      break;
    case Type::Kind::Bool:
      os << "T_Bool";
      break;
    case Type::Kind::Enum:
      os << "T_Enum ";
      strings(cast<EnumType>(t)->labels);
      break;
    case Type::Kind::Tuple:
      os << "T_Tuple ";
      list(cast<TupleType>(t)->elements, [&](const Type *e) { type(e); });
      break;
    case Type::Kind::Array: {
      auto *a = cast<ArrayType>(t);
      os << "T_Array (";
      expr(a->length);
      os << ", ";
      type(a->element);
      os << ")";
      break;
    }
    case Type::Kind::Record:
      os << "T_Record ";
      fields(cast<StructuredType>(t)->fields);
      break;
    case Type::Kind::Exception:
      os << "T_Exception ";
      fields(cast<StructuredType>(t)->fields);
      break;
    case Type::Kind::Collection:
      os << "T_Collection ";
      fields(cast<StructuredType>(t)->fields);
      break;
    case Type::Kind::Named:
      os << "T_Named ";
      string(cast<NamedType>(t)->name);
      break;
    }
    os << ")";
  }

  void ranges(ArrayRef<BitRange> elements) {
    list(elements, [&](const BitRange &r) {
      os << "(" << r.first << ", " << r.second << ")";
    });
  }

  void lexpr(const LExpr *e) {
    open(e->loc, e->type);
    switch (e->kind) {
    case LExpr::Kind::Discard:
      os << "LE_Discard";
      break;
    case LExpr::Kind::Var:
      os << "LE_Var ";
      string(cast<VarLExpr>(e)->name);
      break;
    case LExpr::Kind::Slice: {
      auto *s = cast<SliceLExpr>(e);
      os << "LE_Slice (";
      lexpr(s->base);
      os << ", ";
      slices(s->slices);
      os << ")";
      break;
    }
    case LExpr::Kind::SetArray: {
      auto *s = cast<SetArrayLExpr>(e);
      os << "LE_SetArray (";
      lexpr(s->base);
      os << ", ";
      expr(s->index);
      os << ")";
      break;
    }
    case LExpr::Kind::SetField: {
      auto *s = cast<SetFieldLExpr>(e);
      os << "LE_SetField (";
      lexpr(s->base);
      os << ", ";
      string(s->field);
      os << ")";
      break;
    }
    case LExpr::Kind::SetFields: {
      auto *s = cast<SetFieldsLExpr>(e);
      os << "LE_SetFields (";
      lexpr(s->base);
      os << ", ";
      strings(s->fields);
      os << ", ";
      ranges(s->ranges);
      os << ")";
      break;
    }
    case LExpr::Kind::SetCollectionFields: {
      auto *s = cast<SetCollectionFieldsLExpr>(e);
      os << "LE_SetCollectionFields (";
      string(s->collection);
      os << ", ";
      strings(s->fields);
      os << ", ";
      ranges(s->ranges);
      os << ")";
      break;
    }
    case LExpr::Kind::Destructuring:
      os << "LE_Destructuring ";
      list(cast<DestructuringLExpr>(e)->elements,
           [&](const LExpr *l) { lexpr(l); });
      break;
    }
    os << ")";
  }

  void optionalExpr(const Expr *e) {
    option(e, [&](const Expr *x) { expr(x); });
  }

  void stmt(const Stmt *s) {
    open(s->loc);
    stmtDesc(s);
    os << ")";
  }

  /// Prints a sequence as nested S_Seq nodes. The nesting is printed
  /// iteratively because sequences can be long.
  void seq(ArrayRef<Stmt *> stmts) {
    size_t n = stmts.size();
    for (size_t i = 0; i + 1 < n; ++i) {
      if (i)
        open(Location());
      os << "S_Seq (";
      stmt(stmts[i]);
      os << ", ";
    }
    stmt(stmts[n - 1]);
    for (size_t i = 0; i + 1 < n; ++i)
      os << (i ? "))" : ")");
  }

  /// Prints a chain of conditionals as nested S_Cond nodes.
  void cond(const CondStmt *s) {
    size_t n = s->branches.size();
    for (size_t i = 0; i < n; ++i) {
      if (i)
        open(Location());
      os << "S_Cond (";
      expr(s->branches[i].cond);
      os << ", ";
      stmt(s->branches[i].body);
      os << ", ";
    }
    stmt(s->elseStmt);
    for (size_t i = 0; i < n; ++i)
      os << (i ? "))" : ")");
  }

  void stmtDesc(const Stmt *s) {
    switch (s->kind) {
    case Stmt::Kind::Pass:
      os << "SPass";
      return;
    case Stmt::Kind::Seq:
      seq(cast<SeqStmt>(s)->stmts);
      return;
    case Stmt::Kind::Decl: {
      auto *d = cast<DeclStmt>(s);
      os << "S_Decl (";
      string(d->isLet ? "LDK_Let" : "LDK_Var");
      os << ", ";
      if (d->isTuple) {
        os << "LDI_Tuple ";
        strings(d->names);
      } else {
        os << "LDI_Var ";
        string(d->names[0]);
      }
      os << ", ";
      option(d->declType, [&](const Type *t) { type(t); });
      os << ", ";
      optionalExpr(d->init);
      os << ")";
      return;
    }
    case Stmt::Kind::Assign: {
      auto *a = cast<AssignStmt>(s);
      os << "S_Assign (";
      lexpr(a->lhs);
      os << ", ";
      expr(a->rhs);
      os << ")";
      return;
    }
    case Stmt::Kind::Call:
      os << "S_Call ";
      callFields(cast<CallStmt>(s)->call);
      return;
    case Stmt::Kind::Return:
      os << "S_Return (";
      optionalExpr(cast<ReturnStmt>(s)->value);
      os << ")";
      return;
    case Stmt::Kind::Cond:
      cond(cast<CondStmt>(s));
      return;
    case Stmt::Kind::Assert:
      os << "S_Assert (";
      expr(cast<AssertStmt>(s)->cond);
      os << ")";
      return;
    case Stmt::Kind::For: {
      auto *f = cast<ForStmt>(s);
      os << "S_For { index_name=";
      string(f->indexName);
      os << "; start=";
      expr(f->start);
      os << "; dir=" << (f->down ? "Down" : "Up") << "; end_=";
      expr(f->end);
      os << "; body=";
      stmt(f->body);
      os << "; limit=";
      optionalExpr(f->limit);
      os << " }";
      return;
    }
    case Stmt::Kind::While: {
      auto *w = cast<WhileStmt>(s);
      os << "S_While(";
      expr(w->cond);
      os << ", ";
      optionalExpr(w->limit);
      os << ", ";
      stmt(w->body);
      os << ")";
      return;
    }
    case Stmt::Kind::Repeat: {
      auto *r = cast<RepeatStmt>(s);
      os << "S_Repeat(";
      stmt(r->body);
      os << ", ";
      expr(r->cond);
      os << ", ";
      optionalExpr(r->limit);
      os << ")";
      return;
    }
    case Stmt::Kind::Throw: {
      auto *t = cast<ThrowStmt>(s);
      os << "S_Throw ((";
      expr(t->value);
      os << ", ";
      option(t->exceptionType, [&](const auto &name) { string(*name); });
      os << "))";
      return;
    }
    case Stmt::Kind::Try: {
      auto *t = cast<TryStmt>(s);
      os << "S_Try (";
      stmt(t->body);
      os << ", ";
      list(t->catchers, [&](const Catcher &c) {
        os << "(";
        option(c.name, [&](const auto &name) { string(*name); });
        os << ", ";
        string(c.exceptionType);
        os << ", ";
        stmt(c.body);
        os << ")";
      });
      os << ", ";
      option(t->otherwise, [&](const Stmt *o) { stmt(o); });
      os << ")";
      return;
    }
    case Stmt::Kind::Print: {
      auto *p = cast<PrintStmt>(s);
      os << "S_Print { args = ";
      exprs(p->args);
      os << "; newline = ";
      boolean(p->newline);
      os << "; debug = ";
      boolean(p->debug);
      os << " }";
      return;
    }
    case Stmt::Kind::Unreachable:
      os << "S_Unreachable";
      return;
    case Stmt::Kind::Pragma: {
      auto *p = cast<PragmaStmt>(s);
      os << "S_Pragma (";
      string(p->name);
      os << ", ";
      exprs(p->args);
      os << ")";
      return;
    }
    }
  }

  void decl(const Decl *d) {
    if (options.annotate) {
      os << "[";
      location(d->loc);
      os << "] ";
    }
    switch (d->kind) {
    case Decl::Kind::Func: {
      auto *f = cast<FuncDecl>(d);
      os << "D_Func { name=";
      string(f->name);
      os << "; args=";
      list(f->args, [&](const Parameter &a) {
        os << "(";
        string(a.name);
        os << ", ";
        type(a.type);
        os << ")";
      });
      os << "; body=";
      if (f->body) {
        os << "SB_ASL (";
        stmt(f->body);
        os << ")";
      } else {
        os << "SB_Primitive ";
        boolean(f->primitiveSideEffects);
      }
      os << "; return_type=";
      option(f->returnType, [&](const Type *t) { type(t); });
      os << "; parameters=";
      list(f->parameters, [&](const Parameter &p) {
        os << "(";
        string(p.name);
        os << ", ";
        option(p.type, [&](const Type *t) { type(t); });
        os << ")";
      });
      os << "; subprogram_type=" << subprogramTypeName(f->subprogramType)
         << "; override=";
      option(f->override, [&](const auto &o) {
        os << (*o == Override::Impdef ? "Impdef" : "Implementation");
      });
      os << "; recurse_limit=";
      optionalExpr(f->recurseLimit);
      if (options.annotate) {
        static const char *const qualifiers[] = {"Pure", "Readonly",
                                                 "Noreturn"};
        os << "; qualifier=";
        option(f->qualifier, [&](const auto &q) {
          os << qualifiers[static_cast<unsigned>(*q)];
        });
        os << "; builtin=";
        boolean(f->builtin);
      }
      os << " }";
      break;
    }
    case Decl::Kind::GlobalStorage: {
      static const char *const keywords[] = {"GDK_Constant", "GDK_Config",
                                             "GDK_Let", "GDK_Var"};
      auto *g = cast<GlobalStorageDecl>(d);
      os << "D_GlobalStorage { name=";
      string(g->name);
      os << "; keyword=" << keywords[static_cast<unsigned>(g->keyword)]
         << "; ty=";
      option(g->declType, [&](const Type *t) { type(t); });
      os << "; initial_value=";
      optionalExpr(g->init);
      os << "}";
      break;
    }
    case Decl::Kind::Type: {
      auto *t = cast<TypeDecl>(d);
      os << "D_TypeDecl (";
      string(t->name);
      os << ", ";
      type(t->declType);
      os << ")";
      break;
    }
    case Decl::Kind::Pragma: {
      auto *p = cast<PragmaDecl>(d);
      os << "D_Pragma (";
      string(p->name);
      os << ", ";
      exprs(p->args);
      os << ")";
      break;
    }
    }
  }
};

} // namespace

void isakit::asl::printSerialized(llvm::raw_ostream &os,
                                  const Program &program,
                                  PrintOptions options) {
  SerializedPrinter(os, program, options).print();
}
