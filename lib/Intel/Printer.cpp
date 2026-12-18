//===- Printer.cpp - Printer for ISA ASTs ---------------------------------===//
//
// The printer follows the Dump module of spec/x86_64/serialize/
// iii_serialize.ml exactly, so that its output can be compared with
// `iii-serialize --dump`.
//
//===----------------------------------------------------------------------===//

#include "isakit/Intel/Printer.h"

#include "llvm/Support/Casting.h"

using namespace isakit::intel;
using llvm::ArrayRef;
using llvm::cast;
using llvm::StringRef;

namespace {

StringRef binopName(Binop op) {
  static const char *const names[] = {
      "Binop_Eq",       "Binop_NtEq",   "Binop_Gt",         "Binop_GtEq",
      "Binop_Lt",       "Binop_LtEq",   "Binop_Plus",       "Binop_Minus",
      "Binop_Multiply", "Binop_Divide", "Binop_Remainder",  "Binop_Power",
      "Binop_ShiftL",   "Binop_ShiftR", "Binop_AndThen",    "Binop_OrElse",
      "Binop_Or",       "Binop_Xor",    "Binop_And",        "Binop_Append",
      "Binop_DUMMY",    "Binop_Quot",   "Binop_Rem",        "Binop_Div_exact",
      "Binop_Divrm",    "Binop_Mod",    "Binop_BoolImplies"};
  return names[static_cast<unsigned>(op)];
}

StringRef unopName(Unop op) {
  return op == Unop::Negate ? "Unop_Negate" : "Unop_Not";
}

StringRef canThrowName(CanThrow ct) {
  static const char *const names[] = {"NoThrow", "MayThrow", "AlwaysThrow"};
  return names[static_cast<unsigned>(ct)];
}

class DumpPrinter {
public:
  DumpPrinter(llvm::raw_ostream &os, const Program &program)
      : os(os), program(program) {}

  void print() {
    for (const Decl *d : program.getDecls()) {
      decl(d);
      os << "\n";
    }
  }

private:
  llvm::raw_ostream &os;
  const Program &program;

  /// Prints a constructor with arguments: its name, then the arguments that
  /// the callbacks print, separated by commas, in parentheses.
  template <typename... F> void ctor(StringRef name, F &&...args) {
    os << name;
    if constexpr (sizeof...(args) > 0) {
      os << " (";
      bool first = true;
      ((first ? void(first = false) : void(os << ", "), args()), ...);
      os << ")";
    }
  }

  /// Prints a tuple of the values that the callbacks print.
  template <typename... F> void tuple(F &&...args) {
    os << "(";
    bool first = true;
    ((first ? void(first = false) : void(os << ", "), args()), ...);
    os << ")";
  }

  template <typename T, typename F> void list(ArrayRef<T> elements, F print) {
    os << "[";
    for (size_t i = 0; i < elements.size(); ++i) {
      if (i)
        os << "; ";
      print(elements[i]);
    }
    os << "]";
  }

  template <typename F> void option(bool present, F print) {
    if (!present) {
      os << "None";
      return;
    }
    os << "Some (";
    print();
    os << ")";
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

  void ident(const Ident *x) {
    if (!x->tag) {
      string(x->name);
      return;
    }
    std::string text = x->name.str();
    text += "." + std::to_string(*x->tag);
    string(text);
  }

  void idents(ArrayRef<const Ident *> xs) {
    list(xs, [&](const Ident *x) { ident(x); });
  }

  void optionalIdent(const Ident *x) {
    option(x, [&] { ident(x); });
  }

  void position(const Position &p) {
    tuple([&] { string(program.getFiles()[p.file]); }, [&] { os << p.line; },
          [&] { os << p.column; }, [&] { os << p.offset; });
  }

  void location(const Location &l) {
    switch (l.kind) {
    case Location::Kind::Unknown:
      ctor("Unknown");
      return;
    case Location::Kind::Int:
      ctor(
          "Int", [&] { string(l.label); },
          [&] { option(l.inner, [&] { location(*l.inner); }); });
      return;
    case Location::Kind::Generated:
      ctor("Generated", [&] { location(*l.inner); });
      return;
    case Location::Kind::Range:
      ctor("Range", [&] { position(l.start); }, [&] { position(l.end); });
      return;
    }
  }

  void value(const Value &v) {
    switch (v.kind) {
    case Value::Kind::Bool:
      ctor("VBool", [&] { boolean(v.boolValue); });
      return;
    case Value::Kind::Enum:
      ctor("VEnum", [&] { ident(v.label); }, [&] { os << v.index; });
      return;
    case Value::Kind::Int:
      ctor("VInt", [&] { os << v.text; });
      return;
    case Value::Kind::Bits:
      ctor("VBits", [&] { os << v.width; }, [&] { os << v.text; });
      return;
    case Value::Kind::IntN:
      ctor("VIntN", [&] { os << v.width; }, [&] { os << v.text; });
      return;
    case Value::Kind::Mask:
      ctor(
          "VMask", [&] { os << v.width; }, [&] { os << v.text; },
          [&] { os << v.second; });
      return;
    case Value::Kind::Slice:
      ctor("VSlice", [&] { os << v.text; }, [&] { os << v.second; });
      return;
    case Value::Kind::String:
      ctor("VString", [&] { string(v.text); });
      return;
    case Value::Kind::Tuple:
      ctor("VTuple",
           [&] { list(v.elements, [&](const Value &e) { value(e); }); });
      return;
    }
  }

  void slice(const Slice &s) {
    static const char *const names[] = {"Slice_Single", "Slice_HiLo",
                                        "Slice_LoWd", "Slice_HiWd",
                                        "Slice_Element"};
    StringRef name = names[static_cast<unsigned>(s.kind)];
    if (s.kind == Slice::Kind::Single)
      ctor(name, [&] { expr(s.first); });
    else
      ctor(name, [&] { expr(s.first); }, [&] { expr(s.second); });
  }

  void slices(ArrayRef<Slice> ss) {
    list(ss, [&](const Slice &s) { slice(s); });
  }

  void pattern(const Pattern &p) {
    auto patterns = [&] {
      list(p.elements, [&](const Pattern &e) { pattern(e); });
    };
    switch (p.kind) {
    case Pattern::Kind::Lit:
      ctor("Pat_Lit", [&] { value(p.value); });
      return;
    case Pattern::Kind::Const:
      ctor("Pat_Const", [&] { ident(p.name); });
      return;
    case Pattern::Kind::Wildcard:
      ctor("Pat_Wildcard");
      return;
    case Pattern::Kind::Tuple:
      ctor("Pat_Tuple", patterns);
      return;
    case Pattern::Kind::Set:
      ctor("Pat_Set", patterns);
      return;
    case Pattern::Kind::Range:
      ctor("Pat_Range", [&] { expr(p.first); }, [&] { expr(p.second); });
      return;
    case Pattern::Kind::Single:
      ctor("Pat_Single", [&] { expr(p.first); });
      return;
    }
  }

  void arguments(ArrayRef<Argument> args) {
    list(args, [&](const Argument &a) {
      tuple([&] { optionalIdent(a.name); }, [&] { expr(a.value); });
    });
  }

  void exprs(ArrayRef<Expr *> es) {
    list(es, [&](const Expr *e) { expr(e); });
  }

  void optionalExpr(const Expr *e) {
    option(e, [&] { expr(e); });
  }

  void type(const Type *t) {
    switch (t->kind) {
    case Type::Kind::Integer: {
      auto *i = cast<IntegerType>(t);
      ctor("Type_Integer", [&] {
        option(i->constrained, [&] {
          list(i->ranges, [&](const SetRange &r) {
            if (!r.isRange)
              ctor("Set_Single", [&] { expr(r.low); });
            else
              ctor(
                  "Set_Range", [&] { optionalExpr(r.low); },
                  [&] { optionalExpr(r.high); });
          });
        });
      });
      return;
    }
    case Type::Kind::Bits: {
      auto *b = cast<BitsType>(t);
      ctor(
          "Type_Bits", [&] { expr(b->width); },
          [&] {
            list(b->fields, [&](const BitField &f) {
              tuple([&] { slices(f.slices); }, [&] { ident(f.name); });
            });
          });
      return;
    }
    case Type::Kind::Constructor: {
      auto *c = cast<ConstructorType>(t);
      ctor(
          "Type_Constructor", [&] { ident(c->name); }, [&] { exprs(c->args); });
      return;
    }
    case Type::Kind::OfExpr:
      ctor("Type_OfExpr", [&] { expr(cast<OfExprType>(t)->expr); });
      return;
    case Type::Kind::Array: {
      auto *a = cast<ArrayType>(t);
      ctor(
          "Type_Array",
          [&] {
            if (a->index.isEnum)
              ctor("Index_Enum", [&] { ident(a->index.enumName); });
            else
              ctor("Index_Int", [&] { expr(a->index.size); });
          },
          [&] { type(a->element); });
      return;
    }
    case Type::Kind::Tuple:
      ctor("Type_Tuple", [&] {
        list(cast<TupleType>(t)->elements, [&](const Type *e) { type(e); });
      });
      return;
    }
  }

  void optionalType(const Type *t) {
    option(t, [&] { type(t); });
  }

  void expr(const Expr *e) {
    switch (e->kind) {
    case Expr::Kind::If: {
      auto *x = cast<IfExpr>(e);
      ctor(
          "Expr_If",
          [&] {
            list(x->branches, [&](const ElsIfExpr &b) {
              tuple([&] { expr(b.cond); }, [&] { expr(b.value); });
            });
          },
          [&] { expr(x->elseValue); });
      return;
    }
    case Expr::Kind::Let: {
      auto *x = cast<LetExpr>(e);
      ctor(
          "Expr_Let", [&] { ident(x->name); }, [&] { type(x->type); },
          [&] { expr(x->value); }, [&] { expr(x->body); });
      return;
    }
    case Expr::Kind::Assert: {
      auto *x = cast<AssertExpr>(e);
      ctor(
          "Expr_Assert", [&] { expr(x->cond); }, [&] { expr(x->value); },
          [&] { location(x->loc); });
      return;
    }
    case Expr::Kind::Binop: {
      auto *x = cast<BinopExpr>(e);
      ctor(
          "Expr_Binop", [&] { expr(x->lhs); }, [&] { os << binopName(x->op); },
          [&] { expr(x->rhs); });
      return;
    }
    case Expr::Kind::Unop: {
      auto *x = cast<UnopExpr>(e);
      ctor(
          "Expr_Unop", [&] { os << unopName(x->op); },
          [&] { expr(x->operand); });
      return;
    }
    case Expr::Kind::Field: {
      auto *x = cast<FieldExpr>(e);
      ctor("Expr_Field", [&] { expr(x->base); }, [&] { ident(x->field); });
      return;
    }
    case Expr::Kind::Fields: {
      auto *x = cast<FieldsExpr>(e);
      ctor("Expr_Fields", [&] { expr(x->base); }, [&] { idents(x->fields); });
      return;
    }
    case Expr::Kind::Slices: {
      auto *x = cast<SlicesExpr>(e);
      ctor(
          "Expr_Slices", [&] { type(x->type); }, [&] { expr(x->base); },
          [&] { slices(x->slices); });
      return;
    }
    case Expr::Kind::WithChanges: {
      auto *x = cast<WithChangesExpr>(e);
      ctor(
          "Expr_WithChanges", [&] { type(x->type); }, [&] { expr(x->base); },
          [&] {
            list(x->changes, [&](const ChangeAssign &c) {
              tuple(
                  [&] {
                    if (c.change.isField)
                      ctor("Change_Field", [&] { ident(c.change.field); });
                    else
                      ctor("Change_Slices", [&] { slices(c.change.slices); });
                  },
                  [&] { expr(c.value); });
            });
          });
      return;
    }
    case Expr::Kind::Record: {
      auto *x = cast<RecordExpr>(e);
      ctor(
          "Expr_Record", [&] { ident(x->name); },
          [&] { arguments(x->typeArgs); },
          [&] {
            list(x->fields, [&](const FieldAssign &f) {
              tuple([&] { ident(f.field); }, [&] { expr(f.value); });
            });
          });
      return;
    }
    case Expr::Kind::ArrayInit: {
      auto *x = cast<ArrayInitExpr>(e);
      ctor(
          "Expr_ArrayInit", [&] { type(x->type); },
          [&] { exprs(x->elements); });
      return;
    }
    case Expr::Kind::In: {
      auto *x = cast<InExpr>(e);
      ctor("Expr_In", [&] { expr(x->operand); }, [&] { pattern(x->pattern); });
      return;
    }
    case Expr::Kind::Var:
      ctor("Expr_Var", [&] { ident(cast<VarExpr>(e)->name); });
      return;
    case Expr::Kind::Tuple:
      ctor("Expr_Tuple", [&] { exprs(cast<TupleExpr>(e)->elements); });
      return;
    case Expr::Kind::Unknown:
      ctor("Expr_Unknown", [&] { type(cast<UnknownExpr>(e)->type); });
      return;
    case Expr::Kind::AsType: {
      auto *x = cast<AsTypeExpr>(e);
      ctor("Expr_AsType", [&] { expr(x->operand); }, [&] { type(x->type); });
      return;
    }
    case Expr::Kind::UApply: {
      auto *x = cast<UApplyExpr>(e);
      ctor(
          "Expr_UApply", [&] { expr(x->callee); },
          [&] { boolean(x->arraySyntax); }, [&] { arguments(x->args); },
          [&] { os << canThrowName(x->throws); });
      return;
    }
    case Expr::Kind::TApply: {
      auto *x = cast<TApplyExpr>(e);
      ctor(
          "Expr_TApply", [&] { ident(x->name); }, [&] { exprs(x->typeArgs); },
          [&] { exprs(x->args); }, [&] { os << canThrowName(x->throws); });
      return;
    }
    case Expr::Kind::Concat: {
      auto *x = cast<ConcatExpr>(e);
      ctor(
          "Expr_Concat", [&] { exprs(x->widths); },
          [&] { exprs(x->elements); });
      return;
    }
    case Expr::Kind::Array: {
      auto *x = cast<ArrayExpr>(e);
      ctor("Expr_Array", [&] { expr(x->base); }, [&] { expr(x->index); });
      return;
    }
    case Expr::Kind::Slice:
      ctor("Expr_Slice", [&] { slice(cast<SliceExpr>(e)->slice); });
      return;
    case Expr::Kind::Lit:
      ctor("Expr_Lit", [&] { value(cast<LitExpr>(e)->value); });
      return;
    }
  }

  void lexpr(const LExpr *l) {
    switch (l->kind) {
    case LExpr::Kind::Wildcard:
      ctor("LExpr_Wildcard");
      return;
    case LExpr::Kind::Var:
      ctor("LExpr_Var", [&] { ident(cast<VarLExpr>(l)->name); });
      return;
    case LExpr::Kind::Field: {
      auto *x = cast<FieldLExpr>(l);
      ctor("LExpr_Field", [&] { lexpr(x->base); }, [&] { ident(x->field); });
      return;
    }
    case LExpr::Kind::Fields: {
      auto *x = cast<FieldsLExpr>(l);
      ctor("LExpr_Fields", [&] { lexpr(x->base); }, [&] { idents(x->fields); });
      return;
    }
    case LExpr::Kind::Slices: {
      auto *x = cast<SlicesLExpr>(l);
      ctor(
          "LExpr_Slices", [&] { type(x->type); }, [&] { lexpr(x->base); },
          [&] { slices(x->slices); });
      return;
    }
    case LExpr::Kind::BitTuple: {
      auto *x = cast<BitTupleLExpr>(l);
      ctor(
          "LExpr_BitTuple", [&] { exprs(x->widths); },
          [&] { lexprs(x->elements); });
      return;
    }
    case LExpr::Kind::Tuple:
      ctor("LExpr_Tuple", [&] { lexprs(cast<TupleLExpr>(l)->elements); });
      return;
    case LExpr::Kind::Array: {
      auto *x = cast<ArrayLExpr>(l);
      ctor("LExpr_Array", [&] { lexpr(x->base); }, [&] { expr(x->index); });
      return;
    }
    case LExpr::Kind::Write: {
      auto *x = cast<WriteLExpr>(l);
      ctor(
          "LExpr_Write", [&] { ident(x->setter); }, [&] { exprs(x->typeArgs); },
          [&] { exprs(x->args); }, [&] { os << canThrowName(x->throws); });
      return;
    }
    case LExpr::Kind::ReadWrite: {
      auto *x = cast<ReadWriteLExpr>(l);
      ctor(
          "LExpr_ReadWrite", [&] { ident(x->getter); },
          [&] { ident(x->setter); }, [&] { exprs(x->typeArgs); },
          [&] { exprs(x->args); }, [&] { os << canThrowName(x->throws); });
      return;
    }
    }
  }

  void lexprs(ArrayRef<LExpr *> ls) {
    list(ls, [&](const LExpr *l) { lexpr(l); });
  }

  void declItem(const DeclItem &d) {
    switch (d.kind) {
    case DeclItem::Kind::Var:
      ctor(
          "DeclItem_Var", [&] { ident(d.name); },
          [&] { optionalType(d.type); });
      return;
    case DeclItem::Kind::Tuple:
      ctor("DeclItem_Tuple",
           [&] { list(d.elements, [&](const DeclItem &e) { declItem(e); }); });
      return;
    case DeclItem::Kind::BitTuple:
      ctor("DeclItem_BitTuple", [&] {
        list(d.fields, [&](const BitTupleItem &f) {
          tuple([&] { optionalIdent(f.name); }, [&] { type(f.type); });
        });
      });
      return;
    case DeclItem::Kind::Wildcard:
      ctor("DeclItem_Wildcard", [&] { optionalType(d.type); });
      return;
    }
  }

  void stmts(ArrayRef<Stmt *> ss) {
    list(ss, [&](const Stmt *s) { stmt(s); });
  }

  void block(const Block &b) {
    tuple([&] { stmts(b.stmts); }, [&] { location(b.loc); });
  }

  void optionalBlock(const Block *b) {
    option(b, [&] { block(*b); });
  }

  void stmt(const Stmt *s) {
    auto loc = [&] { location(s->loc); };
    switch (s->kind) {
    case Stmt::Kind::Block:
      ctor("Stmt_Block", [&] { stmts(cast<BlockStmt>(s)->stmts); }, loc);
      return;
    case Stmt::Kind::VarDecl: {
      auto *x = cast<VarDeclStmt>(s);
      ctor(
          "Stmt_VarDecl", [&] { boolean(x->constant); },
          [&] { declItem(x->item); }, [&] { expr(x->init); }, loc);
      return;
    }
    case Stmt::Kind::Assign: {
      auto *x = cast<AssignStmt>(s);
      ctor(
          "Stmt_Assign", [&] { lexpr(x->target); }, [&] { expr(x->value); },
          loc);
      return;
    }
    case Stmt::Kind::Return:
      ctor("Stmt_Return", [&] { expr(cast<ReturnStmt>(s)->value); }, loc);
      return;
    case Stmt::Kind::Assert:
      ctor("Stmt_Assert", [&] { expr(cast<AssertStmt>(s)->cond); }, loc);
      return;
    case Stmt::Kind::Throw:
      ctor("Stmt_Throw", [&] { expr(cast<ThrowStmt>(s)->value); }, loc);
      return;
    case Stmt::Kind::UCall: {
      auto *x = cast<UCallStmt>(s);
      ctor(
          "Stmt_UCall", [&] { ident(x->name); }, [&] { arguments(x->args); },
          [&] { os << canThrowName(x->throws); }, loc);
      return;
    }
    case Stmt::Kind::TCall: {
      auto *x = cast<TCallStmt>(s);
      ctor(
          "Stmt_TCall", [&] { ident(x->name); }, [&] { exprs(x->typeArgs); },
          [&] { exprs(x->args); }, [&] { os << canThrowName(x->throws); }, loc);
      return;
    }
    case Stmt::Kind::VarDeclsNoInit: {
      auto *x = cast<VarDeclsNoInitStmt>(s);
      ctor(
          "Stmt_VarDeclsNoInit", [&] { idents(x->names); },
          [&] { type(x->type); }, loc);
      return;
    }
    case Stmt::Kind::If: {
      auto *x = cast<IfStmt>(s);
      ctor(
          "Stmt_If",
          [&] {
            list(x->branches, [&](const ElsIfStmt &b) {
              tuple([&] { expr(b.cond); }, [&] { stmts(b.body); },
                    [&] { location(b.loc); });
            });
          },
          [&] { block(x->elseBlock); }, loc);
      return;
    }
    case Stmt::Kind::Case: {
      auto *x = cast<CaseStmt>(s);
      ctor(
          "Stmt_Case", [&] { expr(x->subject); },
          [&] { optionalType(x->type); },
          [&] {
            list(x->alts, [&](const Alt &a) {
              ctor(
                  "Alt_Alt",
                  [&] {
                    list(a.patterns, [&](const Pattern &p) { pattern(p); });
                  },
                  [&] { optionalExpr(a.guard); }, [&] { stmts(a.body); },
                  [&] { location(a.loc); });
            });
          },
          [&] { optionalBlock(x->otherwise); }, loc);
      return;
    }
    case Stmt::Kind::For: {
      auto *x = cast<ForStmt>(s);
      ctor(
          "Stmt_For", [&] { ident(x->var); }, [&] { type(x->type); },
          [&] { expr(x->start); },
          [&] {
            os << (x->direction == Direction::Up ? "Direction_Up"
                                                 : "Direction_Down");
          },
          [&] { expr(x->stop); }, [&] { stmts(x->body); }, loc);
      return;
    }
    case Stmt::Kind::While: {
      auto *x = cast<WhileStmt>(s);
      ctor("Stmt_While", [&] { expr(x->cond); }, [&] { stmts(x->body); }, loc);
      return;
    }
    case Stmt::Kind::Repeat: {
      auto *x = cast<RepeatStmt>(s);
      ctor(
          "Stmt_Repeat", [&] { stmts(x->body); }, [&] { expr(x->cond); },
          [&] { position(x->condPos); }, loc);
      return;
    }
    case Stmt::Kind::Try: {
      auto *x = cast<TryStmt>(s);
      ctor(
          "Stmt_Try", [&] { stmts(x->body); }, [&] { position(x->catchPos); },
          [&] {
            list(x->catchers, [&](const Catcher &c) {
              ctor(
                  "Catcher_Guarded", [&] { ident(c.name); },
                  [&] { ident(c.exceptionType); }, [&] { stmts(c.body); },
                  [&] { location(c.loc); });
            });
          },
          [&] { optionalBlock(x->otherwise); }, loc);
      return;
    }
    }
  }

  void functionType(const FunctionType &f) {
    os << "{parameters = ";
    list(f.parameters, [&](const TypeParameter &p) {
      tuple([&] { ident(p.name); }, [&] { optionalType(p.type); });
    });
    os << "; args = ";
    list(f.args, [&](const Parameter &p) {
      tuple([&] { ident(p.name); }, [&] { type(p.type); },
            [&] { optionalExpr(p.defaultValue); });
    });
    os << "; setter_arg = ";
    option(f.setterName, [&] {
      tuple([&] { ident(f.setterName); }, [&] { type(f.setterType); });
    });
    os << "; rty = ";
    type(f.returnType);
    os << "; use_array_syntax = ";
    boolean(f.arraySyntax);
    os << "; is_getter_setter = ";
    boolean(f.isGetterSetter);
    os << "; throws = " << canThrowName(f.throws) << "; is_builtin = ";
    boolean(f.isBuiltin);
    os << "}";
  }

  void fields(ArrayRef<Field> fs) {
    list(fs, [&](const Field &f) {
      tuple([&] { ident(f.name); }, [&] { type(f.type); });
    });
  }

  void decl(const Decl *d) {
    auto loc = [&] { location(d->loc); };
    switch (d->kind) {
    case Decl::Kind::BuiltinType:
      ctor(
          "Decl_BuiltinType", [&] { ident(cast<BuiltinTypeDecl>(d)->name); },
          loc);
      return;
    case Decl::Kind::Forward:
      ctor("Decl_Forward", [&] { ident(cast<ForwardDecl>(d)->name); }, loc);
      return;
    case Decl::Kind::Record: {
      auto *x = cast<RecordDecl>(d);
      ctor(
          "Decl_Record", [&] { ident(x->name); },
          [&] { idents(x->parameters); }, [&] { fields(x->fields); }, loc);
      return;
    }
    case Decl::Kind::Exception: {
      auto *x = cast<ExceptionDecl>(d);
      ctor(
          "Decl_Exception", [&] { ident(x->name); }, [&] { fields(x->fields); },
          loc);
      return;
    }
    case Decl::Kind::Typedef: {
      auto *x = cast<TypedefDecl>(d);
      ctor(
          "Decl_Typedef", [&] { ident(x->name); },
          [&] { idents(x->parameters); }, [&] { type(x->type); }, loc);
      return;
    }
    case Decl::Kind::Enum: {
      auto *x = cast<EnumDecl>(d);
      ctor(
          "Decl_Enum", [&] { ident(x->name); }, [&] { idents(x->labels); },
          loc);
      return;
    }
    case Decl::Kind::Var: {
      auto *x = cast<VarDecl>(d);
      ctor("Decl_Var", [&] { ident(x->name); }, [&] { type(x->type); }, loc);
      return;
    }
    case Decl::Kind::Const: {
      auto *x = cast<ConstDecl>(d);
      ctor(
          "Decl_Const", [&] { ident(x->name); }, [&] { optionalType(x->type); },
          [&] { expr(x->value); }, loc);
      return;
    }
    case Decl::Kind::FunType: {
      auto *x = cast<FunTypeDecl>(d);
      ctor(
          "Decl_FunType", [&] { ident(x->name); },
          [&] { functionType(x->type); }, loc);
      return;
    }
    case Decl::Kind::FunDefn: {
      auto *x = cast<FunDefnDecl>(d);
      ctor(
          "Decl_FunDefn", [&] { ident(x->name); },
          [&] { functionType(x->type); }, [&] { stmts(x->body); }, loc);
      return;
    }
    case Decl::Kind::FunInstance: {
      auto *x = cast<FunInstanceDecl>(d);
      ctor(
          "Decl_FunInstance", [&] { ident(x->name); },
          [&] {
            list(x->parameters, [&](const InstanceParameter &p) {
              tuple([&] { ident(p.name); },
                    [&] { option(p.value, [&] { value(*p.value); }); });
            });
          },
          loc);
      return;
    }
    case Decl::Kind::FunFFI: {
      auto *x = cast<FunFFIDecl>(d);
      ctor(
          "Decl_FunFFI", [&] { string(x->foreignName); },
          [&] { boolean(x->isExport); }, [&] { ident(x->name); },
          [&] {
            list(x->parameters, [&](const FFIParameter &p) {
              tuple([&] { ident(p.name); }, [&] { value(p.value); });
            });
          },
          loc);
      return;
    }
    case Decl::Kind::VarFFI: {
      auto *x = cast<VarFFIDecl>(d);
      ctor(
          "Decl_VarFFI", [&] { string(x->foreignName); },
          [&] { boolean(x->isExport); }, [&] { ident(x->name); }, loc);
      return;
    }
    case Decl::Kind::TypeFFI: {
      auto *x = cast<TypeFFIDecl>(d);
      ctor(
          "Decl_TypeFFI", [&] { string(x->foreignName); },
          [&] { boolean(x->isExport); }, [&] { ident(x->name); }, loc);
      return;
    }
    case Decl::Kind::Operator1: {
      auto *x = cast<Operator1Decl>(d);
      ctor(
          "Decl_Operator1", [&] { os << unopName(x->op); },
          [&] { idents(x->functions); }, loc);
      return;
    }
    case Decl::Kind::Operator2: {
      auto *x = cast<Operator2Decl>(d);
      ctor(
          "Decl_Operator2", [&] { os << binopName(x->op); },
          [&] { idents(x->functions); }, loc);
      return;
    }
    case Decl::Kind::Config: {
      auto *x = cast<ConfigDecl>(d);
      ctor(
          "Decl_Config", [&] { ident(x->name); }, [&] { type(x->type); },
          [&] { expr(x->value); }, loc);
      return;
    }
    case Decl::Kind::Use: {
      auto *x = cast<UseDecl>(d);
      ctor("Decl_Use", [&] { ident(x->path); }, [&] { ident(x->alias); }, loc);
      return;
    }
    }
  }
};

} // namespace

void isakit::intel::printDump(llvm::raw_ostream &os, const Program &program) {
  DumpPrinter(os, program).print();
}
