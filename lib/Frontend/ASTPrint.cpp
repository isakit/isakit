#include "slkit/Frontend/ASTPrint.h"
#include "llvm/Support/raw_ostream.h"

using namespace slkit::ast;

// Operator precedence levels (higher = tighter binding).
// From the ASL reference DDI0626, Section 6.6:
//   ".", "[", "[["    left      (10)
//   "IN"              nonassoc  (9)
//   UNOPS (!, -, NOT)           (8)
//   "^"               left      (7)
//   *, DIV, DIVRM, /, MOD, <<, >>  left  (6)
//   +, -, OR, AND, XOR, ::, ++     left  (5)
//   >, >=, <, <=      nonassoc  (4)
//   ==, !=             left      (3)
//   ||, &&, ==>, <=>, as  left   (2)
//   else               nonassoc  (1)

namespace {

enum Prec {
  PREC_COND = 1,
  PREC_LOGICAL = 2,
  PREC_EQUALITY = 3,
  PREC_COMPARE = 4,
  PREC_ADDITIVE = 5,
  PREC_MULTIPLICATIVE = 6,
  PREC_POWER = 7,
  PREC_UNARY = 8,
  PREC_IN = 9,
  PREC_ATOM = 100,
};

int binOpPrec(BinOp op) {
  switch (op) {
  case BinOp::AND:
  case BinOp::OR:
  case BinOp::IMPL:
  case BinOp::BEQ:
    return PREC_LOGICAL;
  case BinOp::EQ:
  case BinOp::NE:
    return PREC_EQUALITY;
  case BinOp::GT:
  case BinOp::GE:
  case BinOp::LT:
  case BinOp::LE:
    return PREC_COMPARE;
  case BinOp::ADD:
  case BinOp::SUB:
  case BinOp::BOR:
  case BinOp::BAND:
  case BinOp::XOR:
  case BinOp::BV_CONCAT:
  case BinOp::STR_CONCAT:
  case BinOp::BIC:
    return PREC_ADDITIVE;
  case BinOp::MUL:
  case BinOp::DIV:
  case BinOp::DIVRM:
  case BinOp::RDIV:
  case BinOp::MOD:
  case BinOp::SHL:
  case BinOp::SHR:
    return PREC_MULTIPLICATIVE;
  case BinOp::POW:
    return PREC_POWER;
  }
  return PREC_ATOM;
}

llvm::StringRef binOpStr(BinOp op) {
  switch (op) {
  case BinOp::AND: return "&&";
  case BinOp::BAND: return "AND";
  case BinOp::BEQ: return "<=>";
  case BinOp::BOR: return "OR";
  case BinOp::DIV: return "DIV";
  case BinOp::DIVRM: return "DIVRM";
  case BinOp::XOR: return "XOR";
  case BinOp::EQ: return "==";
  case BinOp::GT: return ">";
  case BinOp::GE: return ">=";
  case BinOp::IMPL: return "==>";
  case BinOp::LT: return "<";
  case BinOp::LE: return "<=";
  case BinOp::MOD: return "MOD";
  case BinOp::SUB: return "-";
  case BinOp::MUL: return "*";
  case BinOp::NE: return "!=";
  case BinOp::OR: return "||";
  case BinOp::ADD: return "+";
  case BinOp::POW: return "^";
  case BinOp::RDIV: return "/";
  case BinOp::SHL: return "<<";
  case BinOp::SHR: return ">>";
  case BinOp::BV_CONCAT: return "::";
  case BinOp::STR_CONCAT: return "++";
  case BinOp::BIC: return "BIC";
  }
  return "??";
}

llvm::StringRef unOpStr(UnOp op) {
  switch (op) {
  case UnOp::BNOT: return "NOT ";
  case UnOp::NEG: return "-";
  case UnOp::NOT: return "!";
  }
  return "??";
}

class ASTPrinter {
  llvm::raw_ostream &OS;
  unsigned Indent = 0;

  void pad() {
    for (unsigned i = 0; i < Indent; ++i)
      OS << "    ";
  }

  // Emit an identifier, applying transformations to avoid ASL lexer
  // restrictions:
  //   - Prefix "asl" if it starts with "__" (reserved identifiers).
  //   - Replace "-" with "_" (aslref overload suffixes like "Min-1").
  void printIdent(llvm::StringRef name) {
    if (name.starts_with("__"))
      OS << "asl";
    for (char c : name)
      OS << (c == '-' ? '_' : c);
  }

  // Literals

  void printLiteral(const Literal &lit) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, LitInt>)
            OS << v.value;
          else if constexpr (std::is_same_v<T, LitBool>)
            OS << (v.value ? "TRUE" : "FALSE");
          else if constexpr (std::is_same_v<T, LitReal>)
            OS << v.value;
          else if constexpr (std::is_same_v<T, LitBitVector>)
            OS << v.value;
          else if constexpr (std::is_same_v<T, LitString>)
            printString(v.value);
          else if constexpr (std::is_same_v<T, LitLabel>)
            OS << v.value;
        },
        lit);
  }

  void printString(const std::string &s) {
    OS << '"';
    for (char c : s) {
      switch (c) {
      case '"': OS << "\\\""; break;
      case '\\': OS << "\\\\"; break;
      case '\n': OS << "\\n"; break;
      case '\t': OS << "\\t"; break;
      default: OS << c; break;
      }
    }
    OS << '"';
  }

  // Slices

  void printSlice(const Slice &s) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, SliceSingle>)
            printExpr(*v.index);
          else if constexpr (std::is_same_v<T, SliceRange>) {
            printExpr(*v.hi);
            OS << ":";
            printExpr(*v.lo);
          } else if constexpr (std::is_same_v<T, SliceLength>) {
            printExpr(*v.start);
            OS << "+:";
            printExpr(*v.length);
          } else if constexpr (std::is_same_v<T, SliceStar>) {
            printExpr(*v.factor);
            OS << "*:";
            printExpr(*v.length);
          }
        },
        s);
  }

  void printSlices(const std::vector<Slice> &slices) {
    OS << "[";
    for (size_t i = 0; i < slices.size(); ++i) {
      if (i)
        OS << ", ";
      printSlice(slices[i]);
    }
    OS << "]";
  }

  // Patterns

  void printPattern(const Pattern &pat) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, PatAll>)
            OS << "-";
          else if constexpr (std::is_same_v<T, PatAny>) {
            for (size_t i = 0; i < v.patterns.size(); ++i) {
              if (i)
                OS << ", ";
              printPattern(*v.patterns[i]);
            }
          } else if constexpr (std::is_same_v<T, PatGeq>) {
            OS << ">= ";
            printExpr(*v.expr);
          } else if constexpr (std::is_same_v<T, PatLeq>) {
            OS << "<= ";
            printExpr(*v.expr);
          } else if constexpr (std::is_same_v<T, PatMask>)
            OS << v.mask;
          else if constexpr (std::is_same_v<T, PatNot>) {
            OS << "!{";
            printPattern(*v.pattern);
            OS << "}";
          } else if constexpr (std::is_same_v<T, PatRange>) {
            printExpr(*v.lo);
            OS << " .. ";
            printExpr(*v.hi);
          } else if constexpr (std::is_same_v<T, PatSingle>)
            printExpr(*v.expr);
          else if constexpr (std::is_same_v<T, PatTuple>) {
            OS << "(";
            for (size_t i = 0; i < v.patterns.size(); ++i) {
              if (i)
                OS << ", ";
              printPattern(*v.patterns[i]);
            }
            OS << ")";
          }
        },
        pat.desc);
  }

  // Calls

  void printCall(const Call &call) {
    printIdent(call.name);
    if (!call.params.empty()) {
      OS << "{";
      for (size_t i = 0; i < call.params.size(); ++i) {
        if (i)
          OS << ", ";
        printExpr(*call.params[i]);
      }
      OS << "}";
    }
    if (!call.args.empty() || call.params.empty()) {
      OS << "(";
      for (size_t i = 0; i < call.args.size(); ++i) {
        if (i)
          OS << ", ";
        printExpr(*call.args[i]);
      }
      OS << ")";
    }
  }

  // Expressions

  int exprPrec(const Expr &e) const {
    return std::visit(
        [](auto &&v) -> int {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, EBinop>)
            return binOpPrec(v.op);
          else if constexpr (std::is_same_v<T, EUnop>)
            return PREC_UNARY;
          else if constexpr (std::is_same_v<T, ECond>)
            return PREC_COND;
          else if constexpr (std::is_same_v<T, EATC>)
            return PREC_LOGICAL; // "as" is at same level as ||, &&
          else if constexpr (std::is_same_v<T, EPattern>)
            return PREC_IN;
          else
            return PREC_ATOM;
        },
        e.desc);
  }

  void printExpr(const Expr &expr, int minPrec = 0) {
    int myPrec = exprPrec(expr);
    bool needsParens = myPrec < minPrec;
    if (needsParens)
      OS << "(";
    printExprInner(expr);
    if (needsParens)
      OS << ")";
  }

  void printExprInner(const Expr &expr) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, ELiteral>)
            printLiteral(v.value);
          else if constexpr (std::is_same_v<T, EVar>)
            printIdent(v.name);
          else if constexpr (std::is_same_v<T, EATC>) {
            int p = PREC_LOGICAL;
            printExpr(*v.expr, p);
            OS << " as ";
            printTy(*v.ty);
          } else if constexpr (std::is_same_v<T, EBinop>) {
            int p = binOpPrec(v.op);
            // ASL requires parentheses for any nested binop at the same
            // precedence level, so use p + 1 for both sides.
            printExpr(*v.lhs, p + 1);
            OS << " " << binOpStr(v.op) << " ";
            printExpr(*v.rhs, p + 1);
          } else if constexpr (std::is_same_v<T, EUnop>) {
            OS << unOpStr(v.op);
            printExpr(*v.expr, PREC_UNARY);
          } else if constexpr (std::is_same_v<T, ECall>)
            printCall(v.call);
          else if constexpr (std::is_same_v<T, ESlice>) {
            printExpr(*v.expr, PREC_ATOM);
            printSlices(v.slices);
          } else if constexpr (std::is_same_v<T, ECond>) {
            OS << "if ";
            printExpr(*v.cond);
            OS << " then ";
            printExpr(*v.thenE);
            OS << " else ";
            printExpr(*v.elseE, PREC_COND);
          } else if constexpr (std::is_same_v<T, EGetArray>) {
            printExpr(*v.base, PREC_ATOM);
            OS << "[[";
            printExpr(*v.index);
            OS << "]]";
          } else if constexpr (std::is_same_v<T, EGetEnumArray>) {
            printExpr(*v.base, PREC_ATOM);
            OS << "[[";
            printExpr(*v.index);
            OS << "]]";
          } else if constexpr (std::is_same_v<T, EGetField>) {
            printExpr(*v.expr, PREC_ATOM);
            OS << ".";
            printIdent(v.field);
          } else if constexpr (std::is_same_v<T, EGetFields>) {
            printExpr(*v.expr, PREC_ATOM);
            OS << ".[";
            for (size_t i = 0; i < v.fields.size(); ++i) {
              if (i)
                OS << ", ";
              printIdent(v.fields[i]);
            }
            OS << "]";
          } else if constexpr (std::is_same_v<T, EGetCollectionFields>) {
            printIdent(v.name);
            OS << ".[";
            for (size_t i = 0; i < v.fields.size(); ++i) {
              if (i)
                OS << ", ";
              printIdent(v.fields[i]);
            }
            OS << "]";
          } else if constexpr (std::is_same_v<T, EGetItem>) {
            printExpr(*v.expr, PREC_ATOM);
            OS << ".item" << v.index;
          } else if constexpr (std::is_same_v<T, ERecord>) {
            printTy(*v.ty);
            OS << " {";
            for (size_t i = 0; i < v.fields.size(); ++i) {
              if (i)
                OS << ", ";
              printIdent(v.fields[i].first);
              OS << " = ";
              printExpr(*v.fields[i].second);
            }
            OS << "}";
          } else if constexpr (std::is_same_v<T, ETuple>) {
            OS << "(";
            for (size_t i = 0; i < v.exprs.size(); ++i) {
              if (i)
                OS << ", ";
              printExpr(*v.exprs[i]);
            }
            OS << ")";
          } else if constexpr (std::is_same_v<T, EArray>) {
            // No direct syntax; emit as a comprehension-like form.
            OS << "array [[";
            printExpr(*v.length);
            OS << "]] of ";
            printExpr(*v.value);
          } else if constexpr (std::is_same_v<T, EEnumArray>) {
            printIdent(v.enumName);
            OS << " {- }";
          } else if constexpr (std::is_same_v<T, EArbitrary>) {
            OS << "ARBITRARY : ";
            printTy(*v.ty);
          } else if constexpr (std::is_same_v<T, EPattern>) {
            printExpr(*v.expr, PREC_IN + 1);
            OS << " IN ";
            // Check if pattern is PatNot wrapping the set.
            if (auto *notP = std::get_if<PatNot>(&v.pattern->desc)) {
              OS << "!{";
              printPattern(*notP->pattern);
              OS << "}";
            } else {
              OS << "{";
              printPattern(*v.pattern);
              OS << "}";
            }
          }
        },
        expr.desc);
  }

  // Types

  void printConstraintKind(const ConstraintKind &ck) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, CKUnConstrained>) {
            // No constraint suffix.
          } else if constexpr (std::is_same_v<T, CKWellConstrained>) {
            OS << " {";
            for (size_t i = 0; i < v.constraints.size(); ++i) {
              if (i)
                OS << ", ";
              std::visit(
                  [&](auto &&c) {
                    using C = std::decay_t<decltype(c)>;
                    if constexpr (std::is_same_v<C, IntConstraintExact>)
                      printExpr(*c.value);
                    else if constexpr (std::is_same_v<C, IntConstraintRange>) {
                      printExpr(*c.lo);
                      OS << "..";
                      printExpr(*c.hi);
                    }
                  },
                  v.constraints[i]);
            }
            OS << "}";
          } else if constexpr (std::is_same_v<T, CKPendingConstrained>) {
            OS << " {}";
          } else if constexpr (std::is_same_v<T, CKParameterized>) {
            OS << " {";
            printIdent(v.name);
            OS << "}";
          }
        },
        ck);
  }

  void printFields(const std::vector<Field> &fields) {
    OS << " {";
    for (size_t i = 0; i < fields.size(); ++i) {
      if (i)
        OS << ",";
      OS << " ";
      printIdent(fields[i].first);
      OS << ": ";
      printTy(*fields[i].second);
    }
    OS << " }";
  }

  void printBitField(const BitField &bf) {
    printSlices(bf.slices);
    OS << " ";
    printIdent(bf.name);
    if (bf.kind == BitField::Nested) {
      OS << " {";
      for (size_t i = 0; i < bf.nested.size(); ++i) {
        if (i)
          OS << ", ";
        printBitField(bf.nested[i]);
      }
      OS << "}";
    } else if (bf.kind == BitField::Type) {
      OS << ": ";
      printTy(*bf.ty);
    }
  }

  void printTy(const Ty &ty) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, TInt>) {
            OS << "integer";
            printConstraintKind(v.constraints);
          } else if constexpr (std::is_same_v<T, TBits>) {
            OS << "bits(";
            printExpr(*v.width);
            OS << ")";
            if (!v.fields.empty()) {
              OS << " {";
              for (size_t i = 0; i < v.fields.size(); ++i) {
                if (i)
                  OS << ",";
                OS << " ";
                printBitField(v.fields[i]);
              }
              OS << " }";
            }
          } else if constexpr (std::is_same_v<T, TReal>)
            OS << "real";
          else if constexpr (std::is_same_v<T, TString>)
            OS << "string";
          else if constexpr (std::is_same_v<T, TBool>)
            OS << "boolean";
          else if constexpr (std::is_same_v<T, TEnum>) {
            OS << "enumeration {";
            for (size_t i = 0; i < v.labels.size(); ++i) {
              if (i)
                OS << ", ";
              printIdent(v.labels[i]);
            }
            OS << "}";
          } else if constexpr (std::is_same_v<T, TTuple>) {
            OS << "(";
            for (size_t i = 0; i < v.types.size(); ++i) {
              if (i)
                OS << ", ";
              printTy(*v.types[i]);
            }
            OS << ")";
          } else if constexpr (std::is_same_v<T, TArray>) {
            OS << "array [[";
            std::visit(
                [&](auto &&idx) {
                  using I = std::decay_t<decltype(idx)>;
                  if constexpr (std::is_same_v<I, ArrayLengthExpr>)
                    printExpr(*idx.length);
                  else if constexpr (std::is_same_v<I, ArrayLengthEnum>)
                    printIdent(idx.name);
                },
                v.index);
            OS << "]] of ";
            printTy(*v.elementType);
          } else if constexpr (std::is_same_v<T, TRecord>) {
            OS << "record";
            printFields(v.fields);
          } else if constexpr (std::is_same_v<T, TException>) {
            OS << "exception";
            printFields(v.fields);
          } else if constexpr (std::is_same_v<T, TCollection>) {
            OS << "collection";
            printFields(v.fields);
          } else if constexpr (std::is_same_v<T, TNamed>)
            printIdent(v.name);
        },
        ty.desc);
  }

  // L-Expressions

  void printLExpr(const LExpr &lexpr) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, LEDiscard>)
            OS << "-";
          else if constexpr (std::is_same_v<T, LEVar>)
            printIdent(v.name);
          else if constexpr (std::is_same_v<T, LESlice>) {
            printLExpr(*v.lexpr);
            printSlices(v.slices);
          } else if constexpr (std::is_same_v<T, LESetArray>) {
            printLExpr(*v.lexpr);
            OS << "[[";
            printExpr(*v.index);
            OS << "]]";
          } else if constexpr (std::is_same_v<T, LESetEnumArray>) {
            printLExpr(*v.lexpr);
            OS << "[[";
            printExpr(*v.index);
            OS << "]]";
          } else if constexpr (std::is_same_v<T, LESetField>) {
            printLExpr(*v.lexpr);
            OS << ".";
            printIdent(v.field);
          } else if constexpr (std::is_same_v<T, LESetFields>) {
            printLExpr(*v.lexpr);
            OS << ".[";
            for (size_t i = 0; i < v.fields.size(); ++i) {
              if (i)
                OS << ", ";
              printIdent(v.fields[i]);
            }
            OS << "]";
          } else if constexpr (std::is_same_v<T, LESetCollectionFields>) {
            printIdent(v.name);
            OS << ".[";
            for (size_t i = 0; i < v.fields.size(); ++i) {
              if (i)
                OS << ", ";
              printIdent(v.fields[i]);
            }
            OS << "]";
          } else if constexpr (std::is_same_v<T, LEDestructuring>) {
            OS << "(";
            for (size_t i = 0; i < v.lexprs.size(); ++i) {
              if (i)
                OS << ", ";
              printLExpr(*v.lexprs[i]);
            }
            OS << ")";
          }
        },
        lexpr.desc);
  }

  // Statements

  void printLocalDeclItem(const LocalDeclItem &item) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, LDIVar>)
            printIdent(v.name);
          else if constexpr (std::is_same_v<T, LDITuple>) {
            OS << "(";
            for (size_t i = 0; i < v.names.size(); ++i) {
              if (i)
                OS << ", ";
              printIdent(v.names[i]);
            }
            OS << ")";
          }
        },
        item);
  }

  llvm::StringRef declKeywordStr(DeclKeyword kw) {
    switch (kw) {
    case DeclKeyword::Var: return "var";
    case DeclKeyword::Let: return "let";
    }
    return "var";
  }

  // Flatten SSeq chains and print each statement on its own line.
  void printStmtList(const Stmt &stmt) {
    if (auto *seq = std::get_if<SSeq>(&stmt.desc)) {
      printStmtList(*seq->s1);
      printStmtList(*seq->s2);
      return;
    }
    pad();
    printStmt(stmt);
  }

  // Print the elsif/else chain of a conditional.
  void printElse(const Stmt &elseS) {
    if (std::holds_alternative<SPass>(elseS.desc))
      return;
    if (auto *cond = std::get_if<SCond>(&elseS.desc)) {
      pad();
      OS << "elsif ";
      printExpr(*cond->cond);
      OS << " then\n";
      ++Indent;
      printStmtList(*cond->thenS);
      --Indent;
      printElse(*cond->elseS);
      return;
    }
    pad();
    OS << "else\n";
    ++Indent;
    printStmtList(elseS);
    --Indent;
  }

  void printStmt(const Stmt &stmt) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, SPass>)
            OS << "pass;\n";
          else if constexpr (std::is_same_v<T, SSeq>) {
            // Should be handled by printStmtList; fallback.
            printStmt(*v.s1);
            pad();
            printStmt(*v.s2);
          } else if constexpr (std::is_same_v<T, SDecl>) {
            OS << declKeywordStr(v.keyword) << " ";
            printLocalDeclItem(v.item);
            if (v.ty) {
              OS << ": ";
              printTy(**v.ty);
            }
            if (v.init) {
              OS << " = ";
              printExpr(**v.init);
            }
            OS << ";\n";
          } else if constexpr (std::is_same_v<T, SAssign>) {
            printLExpr(*v.lexpr);
            OS << " = ";
            printExpr(*v.expr);
            OS << ";\n";
          } else if constexpr (std::is_same_v<T, SCall>) {
            printCall(v.call);
            OS << ";\n";
          } else if constexpr (std::is_same_v<T, SReturn>) {
            OS << "return";
            if (v.expr) {
              OS << " ";
              printExpr(**v.expr);
            }
            OS << ";\n";
          } else if constexpr (std::is_same_v<T, SCond>) {
            OS << "if ";
            printExpr(*v.cond);
            OS << " then\n";
            ++Indent;
            printStmtList(*v.thenS);
            --Indent;
            printElse(*v.elseS);
            pad();
            OS << "end;\n";
          } else if constexpr (std::is_same_v<T, SAssert>) {
            OS << "assert ";
            printExpr(*v.expr);
            OS << ";\n";
          } else if constexpr (std::is_same_v<T, SFor>) {
            OS << "for ";
            printIdent(v.indexName);
            OS << " = ";
            printExpr(*v.startE);
            OS << (v.dir == ForDirection::Up ? " to " : " downto ");
            printExpr(*v.endE);
            if (v.limit) {
              OS << " looplimit ";
              printExpr(**v.limit);
            }
            OS << " do\n";
            ++Indent;
            printStmtList(*v.body);
            --Indent;
            pad();
            OS << "end;\n";
          } else if constexpr (std::is_same_v<T, SWhile>) {
            OS << "while ";
            printExpr(*v.cond);
            if (v.limit) {
              OS << " looplimit ";
              printExpr(**v.limit);
            }
            OS << " do\n";
            ++Indent;
            printStmtList(*v.body);
            --Indent;
            pad();
            OS << "end;\n";
          } else if constexpr (std::is_same_v<T, SRepeat>) {
            OS << "repeat\n";
            ++Indent;
            printStmtList(*v.body);
            --Indent;
            pad();
            OS << "until ";
            printExpr(*v.cond);
            if (v.limit) {
              OS << " looplimit ";
              printExpr(**v.limit);
            }
            OS << ";\n";
          } else if constexpr (std::is_same_v<T, SThrow>) {
            OS << "throw ";
            printExpr(*v.expr);
            OS << ";\n";
          } else if constexpr (std::is_same_v<T, STry>) {
            OS << "try\n";
            ++Indent;
            printStmtList(*v.body);
            --Indent;
            pad();
            OS << "catch\n";
            ++Indent;
            for (const auto &c : v.catchers) {
              pad();
              OS << "when ";
              if (c.name) {
                printIdent(*c.name);
                OS << ": ";
              }
              printTy(*c.ty);
              OS << " =>\n";
              ++Indent;
              printStmtList(*c.stmt);
              --Indent;
            }
            --Indent;
            if (v.otherwise) {
              ++Indent;
              pad();
              OS << "otherwise =>\n";
              ++Indent;
              printStmtList(**v.otherwise);
              --Indent;
              --Indent;
            }
            pad();
            OS << "end;\n";
          } else if constexpr (std::is_same_v<T, SPrint>) {
            OS << (v.newline ? "println" : "print");
            OS << "(";
            for (size_t i = 0; i < v.args.size(); ++i) {
              if (i)
                OS << ", ";
              printExpr(*v.args[i]);
            }
            OS << ");\n";
          } else if constexpr (std::is_same_v<T, SUnreachable>)
            OS << "unreachable;\n";
          else if constexpr (std::is_same_v<T, SPragma>) {
            OS << "pragma ";
            printIdent(v.name);
            if (!v.args.empty()) {
              OS << " ";
              for (size_t i = 0; i < v.args.size(); ++i) {
                if (i)
                  OS << ", ";
                printExpr(*v.args[i]);
              }
            }
            OS << ";\n";
          }
        },
        stmt.desc);
  }

  // Declarations

  llvm::StringRef globalKeywordStr(GlobalDeclKeyword kw) {
    switch (kw) {
    case GlobalDeclKeyword::Constant: return "constant";
    case GlobalDeclKeyword::Config: return "config";
    case GlobalDeclKeyword::Let: return "let";
    case GlobalDeclKeyword::Var: return "var";
    }
    return "var";
  }

  void printFunc(const Func &f) {
    // Skip primitives (no ASL body) and builtins (part of the standard
    // library, automatically available in aslref).
    if (std::holds_alternative<SubprogramBodyPrimitive>(f.body) || f.builtin)
      return;

    if (f.qualifier) {
      switch (*f.qualifier) {
      case FuncQualifier::Pure: OS << "pure "; break;
      case FuncQualifier::Readonly: OS << "readonly "; break;
      case FuncQualifier::Noreturn: OS << "noreturn "; break;
      }
    }
    if (f.override) {
      switch (*f.override) {
      case OverrideInfo::Impdef: OS << "impdef "; break;
      case OverrideInfo::Implementation: OS << "implementation "; break;
      }
    }
    OS << "func ";
    printIdent(f.name);

    if (!f.parameters.empty()) {
      OS << "{";
      for (size_t i = 0; i < f.parameters.size(); ++i) {
        if (i)
          OS << ", ";
        printIdent(f.parameters[i].first);
        if (f.parameters[i].second) {
          // Skip self-referential constraints like `N: integer{N}` which
          // aslref adds internally but can't be parsed back.
          const auto &ty = **f.parameters[i].second;
          bool selfRef = false;
          if (auto *tint = std::get_if<TInt>(&ty.desc)) {
            if (auto *ck = std::get_if<CKParameterized>(&tint->constraints))
              selfRef = ck->name == f.parameters[i].first;
          }
          if (!selfRef) {
            OS << ": ";
            printTy(ty);
          }
        }
      }
      OS << "}";
    }

    OS << "(";
    for (size_t i = 0; i < f.args.size(); ++i) {
      if (i)
        OS << ", ";
      printIdent(f.args[i].first);
      OS << ": ";
      printTy(*f.args[i].second);
    }
    OS << ")";

    if (f.returnType) {
      OS << " => ";
      printTy(**f.returnType);
    }

    if (f.recurseLimit) {
      OS << " recurselimit ";
      printExpr(**f.recurseLimit);
    }

    std::visit(
        [&](auto &&body) {
          using B = std::decay_t<decltype(body)>;
          if constexpr (std::is_same_v<B, SubprogramBodyASL>) {
            OS << "\nbegin\n";
            ++Indent;
            printStmtList(*body.body);
            --Indent;
            OS << "end;\n";
          } else if constexpr (std::is_same_v<B, SubprogramBodyPrimitive>) {
            OS << ";\n";
          }
        },
        f.body);
  }

  void printGlobalStorage(const GlobalStorage &g) {
    OS << globalKeywordStr(g.keyword) << " ";
    printIdent(g.name);
    if (g.ty) {
      OS << ": ";
      printTy(**g.ty);
    }
    if (g.initialValue &&
        !std::holds_alternative<EArray>((*g.initialValue)->desc)) {
      OS << " = ";
      printExpr(**g.initialValue);
    }
    OS << ";\n";
  }

  void printTypeDecl(const TypeDecl &td) {
    OS << "type ";
    printIdent(td.name);
    OS << " of ";
    // Use ty_decl syntax for the type.
    printTy(*td.ty);
    if (td.subtype) {
      OS << " subtypes ";
      printIdent(td.subtype->first);
      if (!td.subtype->second.empty()) {
        OS << " with";
        printFields(td.subtype->second);
      }
    }
    OS << ";\n";
  }

  void printDecl(const Decl &decl) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, Func>)
            printFunc(v);
          else if constexpr (std::is_same_v<T, GlobalStorage>)
            printGlobalStorage(v);
          else if constexpr (std::is_same_v<T, TypeDecl>)
            printTypeDecl(v);
          else if constexpr (std::is_same_v<T, Pragma>) {
            OS << "pragma ";
            printIdent(v.name);
            if (!v.args.empty()) {
              OS << " ";
              for (size_t i = 0; i < v.args.size(); ++i) {
                if (i)
                  OS << ", ";
                printExpr(*v.args[i]);
              }
            }
            OS << ";\n";
          }
        },
        decl.desc);
  }

public:
  ASTPrinter(llvm::raw_ostream &os) : OS(os) {}

  bool isSkipped(const Decl &decl) {
    if (auto *f = std::get_if<Func>(&decl.desc))
      return std::holds_alternative<SubprogramBodyPrimitive>(f->body) ||
             f->builtin;
    return false;
  }

  void printAST(const AST &ast) {
    bool first = true;
    for (const auto &decl : ast) {
      if (isSkipped(decl))
        continue;
      if (!first)
        OS << "\n";
      first = false;
      printDecl(decl);
    }
  }

  void printDeclPublic(const Decl &d) { printDecl(d); }
  void printExprPublic(const Expr &e) { printExpr(e); }
  void printStmtPublic(const Stmt &s) { printStmt(s); }
  void printTyPublic(const Ty &t) { printTy(t); }
};

} // namespace

namespace slkit {
namespace ast {

void print(const AST &ast, llvm::raw_ostream &os) {
  ASTPrinter(os).printAST(ast);
}

void print(const Decl &decl, llvm::raw_ostream &os) {
  ASTPrinter(os).printDeclPublic(decl);
}

void print(const Expr &expr, llvm::raw_ostream &os) {
  ASTPrinter(os).printExprPublic(expr);
}

void print(const Stmt &stmt, llvm::raw_ostream &os) {
  ASTPrinter(os).printStmtPublic(stmt);
}

void print(const Ty &ty, llvm::raw_ostream &os) {
  ASTPrinter(os).printTyPublic(ty);
}

} // namespace ast
} // namespace slkit
