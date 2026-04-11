#include "slkit/Frontend/ASTDump.h"
#include "llvm/Support/raw_ostream.h"

using namespace slkit::ast;

namespace {

class ASTDumper {
  llvm::raw_ostream &OS;
  unsigned Indent = 0;

  void indent() {
    for (unsigned i = 0; i < Indent; ++i)
      OS << "  ";
  }

  void printPos(const Position &pos) {
    OS << pos.filename << ":" << pos.line << ":" << pos.col;
  }

  // Operators

  llvm::StringRef unOpName(UnOp op) {
    switch (op) {
    case UnOp::BNOT: return "BNOT";
    case UnOp::NEG: return "NEG";
    case UnOp::NOT: return "NOT";
    }
    return "?";
  }

  llvm::StringRef binOpName(BinOp op) {
    switch (op) {
    case BinOp::AND: return "AND";
    case BinOp::BAND: return "BAND";
    case BinOp::BEQ: return "BEQ";
    case BinOp::BOR: return "BOR";
    case BinOp::DIV: return "DIV";
    case BinOp::DIVRM: return "DIVRM";
    case BinOp::XOR: return "XOR";
    case BinOp::EQ: return "EQ";
    case BinOp::GT: return "GT";
    case BinOp::GE: return "GE";
    case BinOp::IMPL: return "IMPL";
    case BinOp::LT: return "LT";
    case BinOp::LE: return "LE";
    case BinOp::MOD: return "MOD";
    case BinOp::SUB: return "SUB";
    case BinOp::MUL: return "MUL";
    case BinOp::NE: return "NE";
    case BinOp::OR: return "OR";
    case BinOp::ADD: return "ADD";
    case BinOp::POW: return "POW";
    case BinOp::RDIV: return "RDIV";
    case BinOp::SHL: return "SHL";
    case BinOp::SHR: return "SHR";
    case BinOp::BV_CONCAT: return "BV_CONCAT";
    case BinOp::STR_CONCAT: return "STR_CONCAT";
    case BinOp::BIC: return "BIC";
    }
    return "?";
  }

  // Literals

  void dumpLiteral(const Literal &lit) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, LitInt>)
            OS << "LitInt(" << v.value << ")";
          else if constexpr (std::is_same_v<T, LitBool>)
            OS << "LitBool(" << (v.value ? "true" : "false") << ")";
          else if constexpr (std::is_same_v<T, LitReal>)
            OS << "LitReal(" << v.value << ")";
          else if constexpr (std::is_same_v<T, LitBitVector>)
            OS << "LitBitVector(" << v.value << ")";
          else if constexpr (std::is_same_v<T, LitString>)
            OS << "LitString(\"" << v.value << "\")";
          else if constexpr (std::is_same_v<T, LitLabel>)
            OS << "LitLabel(" << v.value << ")";
        },
        lit);
  }

  // Slices

  void dumpSlice(const Slice &s) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, SliceSingle>) {
            OS << "SliceSingle\n";
            ++Indent;
            dumpExpr(*v.index);
            --Indent;
          } else if constexpr (std::is_same_v<T, SliceRange>) {
            OS << "SliceRange\n";
            ++Indent;
            indent(); OS << "hi: "; dumpExpr(*v.hi);
            indent(); OS << "lo: "; dumpExpr(*v.lo);
            --Indent;
          } else if constexpr (std::is_same_v<T, SliceLength>) {
            OS << "SliceLength\n";
            ++Indent;
            indent(); OS << "start: "; dumpExpr(*v.start);
            indent(); OS << "length: "; dumpExpr(*v.length);
            --Indent;
          } else if constexpr (std::is_same_v<T, SliceStar>) {
            OS << "SliceStar\n";
            ++Indent;
            indent(); OS << "factor: "; dumpExpr(*v.factor);
            indent(); OS << "length: "; dumpExpr(*v.length);
            --Indent;
          }
        },
        s);
  }

  void dumpSlices(const std::vector<Slice> &slices) {
    for (const auto &s : slices) {
      indent();
      dumpSlice(s);
    }
  }

  // Patterns

  void dumpPattern(const Pattern &pat) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, PatAll>) {
            OS << "PatAll\n";
          } else if constexpr (std::is_same_v<T, PatAny>) {
            OS << "PatAny\n";
            ++Indent;
            for (const auto &p : v.patterns) {
              indent();
              dumpPattern(*p);
            }
            --Indent;
          } else if constexpr (std::is_same_v<T, PatGeq>) {
            OS << "PatGeq\n";
            ++Indent;
            dumpExpr(*v.expr);
            --Indent;
          } else if constexpr (std::is_same_v<T, PatLeq>) {
            OS << "PatLeq\n";
            ++Indent;
            dumpExpr(*v.expr);
            --Indent;
          } else if constexpr (std::is_same_v<T, PatMask>) {
            OS << "PatMask(" << v.mask << ")\n";
          } else if constexpr (std::is_same_v<T, PatNot>) {
            OS << "PatNot\n";
            ++Indent;
            indent();
            dumpPattern(*v.pattern);
            --Indent;
          } else if constexpr (std::is_same_v<T, PatRange>) {
            OS << "PatRange\n";
            ++Indent;
            indent(); OS << "lo: "; dumpExpr(*v.lo);
            indent(); OS << "hi: "; dumpExpr(*v.hi);
            --Indent;
          } else if constexpr (std::is_same_v<T, PatSingle>) {
            OS << "PatSingle\n";
            ++Indent;
            dumpExpr(*v.expr);
            --Indent;
          } else if constexpr (std::is_same_v<T, PatTuple>) {
            OS << "PatTuple\n";
            ++Indent;
            for (const auto &p : v.patterns) {
              indent();
              dumpPattern(*p);
            }
            --Indent;
          }
        },
        pat.desc);
  }

  // Calls

  void dumpCall(const Call &call) {
    OS << "Call " << call.name << "\n";
    ++Indent;
    if (!call.params.empty()) {
      indent();
      OS << "params:\n";
      ++Indent;
      for (const auto &p : call.params) {
        indent();
        dumpExpr(*p);
      }
      --Indent;
    }
    if (!call.args.empty()) {
      indent();
      OS << "args:\n";
      ++Indent;
      for (const auto &a : call.args) {
        indent();
        dumpExpr(*a);
      }
      --Indent;
    }
    --Indent;
  }

  // Expressions

  void dumpExpr(const Expr &expr) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, ELiteral>) {
            dumpLiteral(v.value);
            OS << "\n";
          } else if constexpr (std::is_same_v<T, EVar>) {
            OS << "EVar(" << v.name << ")\n";
          } else if constexpr (std::is_same_v<T, EATC>) {
            OS << "EATC\n";
            ++Indent;
            indent(); OS << "expr: "; dumpExpr(*v.expr);
            indent(); OS << "ty: "; dumpTy(*v.ty);
            --Indent;
          } else if constexpr (std::is_same_v<T, EBinop>) {
            OS << "EBinop(" << binOpName(v.op) << ")\n";
            ++Indent;
            indent(); OS << "lhs: "; dumpExpr(*v.lhs);
            indent(); OS << "rhs: "; dumpExpr(*v.rhs);
            --Indent;
          } else if constexpr (std::is_same_v<T, EUnop>) {
            OS << "EUnop(" << unOpName(v.op) << ")\n";
            ++Indent;
            indent(); dumpExpr(*v.expr);
            --Indent;
          } else if constexpr (std::is_same_v<T, ECall>) {
            OS << "E";
            dumpCall(v.call);
          } else if constexpr (std::is_same_v<T, ESlice>) {
            OS << "ESlice\n";
            ++Indent;
            indent(); OS << "expr: "; dumpExpr(*v.expr);
            indent(); OS << "slices:\n";
            ++Indent;
            dumpSlices(v.slices);
            --Indent;
            --Indent;
          } else if constexpr (std::is_same_v<T, ECond>) {
            OS << "ECond\n";
            ++Indent;
            indent(); OS << "cond: "; dumpExpr(*v.cond);
            indent(); OS << "then: "; dumpExpr(*v.thenE);
            indent(); OS << "else: "; dumpExpr(*v.elseE);
            --Indent;
          } else if constexpr (std::is_same_v<T, EGetArray>) {
            OS << "EGetArray\n";
            ++Indent;
            indent(); OS << "base: "; dumpExpr(*v.base);
            indent(); OS << "index: "; dumpExpr(*v.index);
            --Indent;
          } else if constexpr (std::is_same_v<T, EGetEnumArray>) {
            OS << "EGetEnumArray\n";
            ++Indent;
            indent(); OS << "base: "; dumpExpr(*v.base);
            indent(); OS << "index: "; dumpExpr(*v.index);
            --Indent;
          } else if constexpr (std::is_same_v<T, EGetField>) {
            OS << "EGetField(." << v.field << ")\n";
            ++Indent;
            indent(); dumpExpr(*v.expr);
            --Indent;
          } else if constexpr (std::is_same_v<T, EGetFields>) {
            OS << "EGetFields([";
            for (size_t i = 0; i < v.fields.size(); ++i) {
              if (i) OS << ", ";
              OS << v.fields[i];
            }
            OS << "])\n";
            ++Indent;
            indent(); dumpExpr(*v.expr);
            --Indent;
          } else if constexpr (std::is_same_v<T, EGetCollectionFields>) {
            OS << "EGetCollectionFields(" << v.name << ", [";
            for (size_t i = 0; i < v.fields.size(); ++i) {
              if (i) OS << ", ";
              OS << v.fields[i];
            }
            OS << "])\n";
          } else if constexpr (std::is_same_v<T, EGetItem>) {
            OS << "EGetItem(" << v.index << ")\n";
            ++Indent;
            indent(); dumpExpr(*v.expr);
            --Indent;
          } else if constexpr (std::is_same_v<T, ERecord>) {
            OS << "ERecord\n";
            ++Indent;
            indent(); OS << "ty: "; dumpTy(*v.ty);
            for (const auto &[name, val] : v.fields) {
              indent(); OS << name << ": "; dumpExpr(*val);
            }
            --Indent;
          } else if constexpr (std::is_same_v<T, ETuple>) {
            OS << "ETuple\n";
            ++Indent;
            for (const auto &e : v.exprs) {
              indent(); dumpExpr(*e);
            }
            --Indent;
          } else if constexpr (std::is_same_v<T, EArray>) {
            OS << "EArray\n";
            ++Indent;
            indent(); OS << "length: "; dumpExpr(*v.length);
            indent(); OS << "value: "; dumpExpr(*v.value);
            --Indent;
          } else if constexpr (std::is_same_v<T, EEnumArray>) {
            OS << "EEnumArray(" << v.enumName << ")\n";
            ++Indent;
            indent(); OS << "value: "; dumpExpr(*v.value);
            --Indent;
          } else if constexpr (std::is_same_v<T, EArbitrary>) {
            OS << "EArbitrary\n";
            ++Indent;
            indent(); OS << "ty: "; dumpTy(*v.ty);
            --Indent;
          } else if constexpr (std::is_same_v<T, EPattern>) {
            OS << "EPattern\n";
            ++Indent;
            indent(); OS << "expr: "; dumpExpr(*v.expr);
            indent(); OS << "pattern: "; dumpPattern(*v.pattern);
            --Indent;
          }
        },
        expr.desc);
  }

  // Types

  void dumpConstraintKind(const ConstraintKind &ck) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, CKUnConstrained>) {
            OS << "unconstrained";
          } else if constexpr (std::is_same_v<T, CKWellConstrained>) {
            OS << "well-constrained";
            if (!v.constraints.empty()) {
              OS << "(";
              for (size_t i = 0; i < v.constraints.size(); ++i) {
                if (i) OS << ", ";
                std::visit(
                    [&](auto &&c) {
                      using C = std::decay_t<decltype(c)>;
                      if constexpr (std::is_same_v<C, IntConstraintExact>)
                        OS << "exact";
                      else if constexpr (std::is_same_v<C, IntConstraintRange>)
                        OS << "range";
                    },
                    v.constraints[i]);
              }
              OS << ")";
            }
          } else if constexpr (std::is_same_v<T, CKPendingConstrained>) {
            OS << "pending";
          } else if constexpr (std::is_same_v<T, CKParameterized>) {
            OS << "parameterized(" << v.name << ")";
          }
        },
        ck);
  }

  void dumpTy(const Ty &ty) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, TInt>) {
            OS << "TInt(";
            dumpConstraintKind(v.constraints);
            OS << ")\n";
          } else if constexpr (std::is_same_v<T, TBits>) {
            OS << "TBits\n";
            ++Indent;
            indent(); OS << "width: "; dumpExpr(*v.width);
            --Indent;
          } else if constexpr (std::is_same_v<T, TReal>) {
            OS << "TReal\n";
          } else if constexpr (std::is_same_v<T, TString>) {
            OS << "TString\n";
          } else if constexpr (std::is_same_v<T, TBool>) {
            OS << "TBool\n";
          } else if constexpr (std::is_same_v<T, TEnum>) {
            OS << "TEnum([";
            for (size_t i = 0; i < v.labels.size(); ++i) {
              if (i) OS << ", ";
              OS << v.labels[i];
            }
            OS << "])\n";
          } else if constexpr (std::is_same_v<T, TTuple>) {
            OS << "TTuple\n";
            ++Indent;
            for (const auto &t : v.types) {
              indent(); dumpTy(*t);
            }
            --Indent;
          } else if constexpr (std::is_same_v<T, TArray>) {
            OS << "TArray\n";
            ++Indent;
            indent(); OS << "element: "; dumpTy(*v.elementType);
            --Indent;
          } else if constexpr (std::is_same_v<T, TRecord>) {
            OS << "TRecord\n";
            ++Indent;
            for (const auto &[name, fty] : v.fields) {
              indent(); OS << name << ": "; dumpTy(*fty);
            }
            --Indent;
          } else if constexpr (std::is_same_v<T, TException>) {
            OS << "TException\n";
            ++Indent;
            for (const auto &[name, fty] : v.fields) {
              indent(); OS << name << ": "; dumpTy(*fty);
            }
            --Indent;
          } else if constexpr (std::is_same_v<T, TCollection>) {
            OS << "TCollection\n";
            ++Indent;
            for (const auto &[name, fty] : v.fields) {
              indent(); OS << name << ": "; dumpTy(*fty);
            }
            --Indent;
          } else if constexpr (std::is_same_v<T, TNamed>) {
            OS << "TNamed(" << v.name << ")\n";
          }
        },
        ty.desc);
  }

  // L-expressions

  void dumpLExpr(const LExpr &lexpr) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, LEDiscard>) {
            OS << "LEDiscard\n";
          } else if constexpr (std::is_same_v<T, LEVar>) {
            OS << "LEVar(" << v.name << ")\n";
          } else if constexpr (std::is_same_v<T, LESlice>) {
            OS << "LESlice\n";
            ++Indent;
            indent(); OS << "lexpr: "; dumpLExpr(*v.lexpr);
            indent(); OS << "slices:\n";
            ++Indent;
            dumpSlices(v.slices);
            --Indent;
            --Indent;
          } else if constexpr (std::is_same_v<T, LESetArray>) {
            OS << "LESetArray\n";
            ++Indent;
            indent(); OS << "lexpr: "; dumpLExpr(*v.lexpr);
            indent(); OS << "index: "; dumpExpr(*v.index);
            --Indent;
          } else if constexpr (std::is_same_v<T, LESetEnumArray>) {
            OS << "LESetEnumArray\n";
            ++Indent;
            indent(); OS << "lexpr: "; dumpLExpr(*v.lexpr);
            indent(); OS << "index: "; dumpExpr(*v.index);
            --Indent;
          } else if constexpr (std::is_same_v<T, LESetField>) {
            OS << "LESetField(." << v.field << ")\n";
            ++Indent;
            indent(); dumpLExpr(*v.lexpr);
            --Indent;
          } else if constexpr (std::is_same_v<T, LESetFields>) {
            OS << "LESetFields([";
            for (size_t i = 0; i < v.fields.size(); ++i) {
              if (i) OS << ", ";
              OS << v.fields[i];
            }
            OS << "])\n";
            ++Indent;
            indent(); dumpLExpr(*v.lexpr);
            --Indent;
          } else if constexpr (std::is_same_v<T, LESetCollectionFields>) {
            OS << "LESetCollectionFields(" << v.name << ", [";
            for (size_t i = 0; i < v.fields.size(); ++i) {
              if (i) OS << ", ";
              OS << v.fields[i];
            }
            OS << "])\n";
          } else if constexpr (std::is_same_v<T, LEDestructuring>) {
            OS << "LEDestructuring\n";
            ++Indent;
            for (const auto &le : v.lexprs) {
              indent(); dumpLExpr(*le);
            }
            --Indent;
          }
        },
        lexpr.desc);
  }

  // Statements

  llvm::StringRef declKeywordName(DeclKeyword kw) {
    switch (kw) {
    case DeclKeyword::Var: return "var";
    case DeclKeyword::Let: return "let";
    }
    return "?";
  }

  llvm::StringRef forDirName(ForDirection dir) {
    switch (dir) {
    case ForDirection::Up: return "up";
    case ForDirection::Down: return "down";
    }
    return "?";
  }

  void dumpLocalDeclItem(const LocalDeclItem &item) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, LDIVar>) {
            OS << v.name;
          } else if constexpr (std::is_same_v<T, LDITuple>) {
            OS << "(";
            for (size_t i = 0; i < v.names.size(); ++i) {
              if (i) OS << ", ";
              OS << v.names[i];
            }
            OS << ")";
          }
        },
        item);
  }

  void dumpStmt(const Stmt &stmt) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, SPass>) {
            OS << "SPass\n";
          } else if constexpr (std::is_same_v<T, SSeq>) {
            OS << "SSeq\n";
            ++Indent;
            indent(); dumpStmt(*v.s1);
            indent(); dumpStmt(*v.s2);
            --Indent;
          } else if constexpr (std::is_same_v<T, SDecl>) {
            OS << "SDecl(" << declKeywordName(v.keyword) << " ";
            dumpLocalDeclItem(v.item);
            OS << ")\n";
            ++Indent;
            if (v.ty) {
              indent(); OS << "ty: "; dumpTy(**v.ty);
            }
            if (v.init) {
              indent(); OS << "init: "; dumpExpr(**v.init);
            }
            --Indent;
          } else if constexpr (std::is_same_v<T, SAssign>) {
            OS << "SAssign\n";
            ++Indent;
            indent(); OS << "lhs: "; dumpLExpr(*v.lexpr);
            indent(); OS << "rhs: "; dumpExpr(*v.expr);
            --Indent;
          } else if constexpr (std::is_same_v<T, SCall>) {
            OS << "S";
            dumpCall(v.call);
          } else if constexpr (std::is_same_v<T, SReturn>) {
            OS << "SReturn\n";
            if (v.expr) {
              ++Indent;
              indent(); dumpExpr(**v.expr);
              --Indent;
            }
          } else if constexpr (std::is_same_v<T, SCond>) {
            OS << "SCond\n";
            ++Indent;
            indent(); OS << "cond: "; dumpExpr(*v.cond);
            indent(); OS << "then: "; dumpStmt(*v.thenS);
            indent(); OS << "else: "; dumpStmt(*v.elseS);
            --Indent;
          } else if constexpr (std::is_same_v<T, SAssert>) {
            OS << "SAssert\n";
            ++Indent;
            indent(); dumpExpr(*v.expr);
            --Indent;
          } else if constexpr (std::is_same_v<T, SFor>) {
            OS << "SFor(" << v.indexName << ", " << forDirName(v.dir) << ")\n";
            ++Indent;
            indent(); OS << "start: "; dumpExpr(*v.startE);
            indent(); OS << "end: "; dumpExpr(*v.endE);
            if (v.limit) {
              indent(); OS << "limit: "; dumpExpr(**v.limit);
            }
            indent(); OS << "body: "; dumpStmt(*v.body);
            --Indent;
          } else if constexpr (std::is_same_v<T, SWhile>) {
            OS << "SWhile\n";
            ++Indent;
            indent(); OS << "cond: "; dumpExpr(*v.cond);
            if (v.limit) {
              indent(); OS << "limit: "; dumpExpr(**v.limit);
            }
            indent(); OS << "body: "; dumpStmt(*v.body);
            --Indent;
          } else if constexpr (std::is_same_v<T, SRepeat>) {
            OS << "SRepeat\n";
            ++Indent;
            indent(); OS << "body: "; dumpStmt(*v.body);
            indent(); OS << "cond: "; dumpExpr(*v.cond);
            if (v.limit) {
              indent(); OS << "limit: "; dumpExpr(**v.limit);
            }
            --Indent;
          } else if constexpr (std::is_same_v<T, SThrow>) {
            OS << "SThrow\n";
            ++Indent;
            indent(); dumpExpr(*v.expr);
            if (v.ty) {
              indent(); OS << "ty: "; dumpTy(**v.ty);
            }
            --Indent;
          } else if constexpr (std::is_same_v<T, STry>) {
            OS << "STry\n";
            ++Indent;
            indent(); OS << "body: "; dumpStmt(*v.body);
            for (const auto &c : v.catchers) {
              indent(); OS << "catch";
              if (c.name) OS << " " << *c.name;
              OS << ": "; dumpTy(*c.ty);
              ++Indent;
              indent(); dumpStmt(*c.stmt);
              --Indent;
            }
            if (v.otherwise) {
              indent(); OS << "otherwise: "; dumpStmt(**v.otherwise);
            }
            --Indent;
          } else if constexpr (std::is_same_v<T, SPrint>) {
            OS << "SPrint";
            if (v.debug) OS << "(debug)";
            if (v.newline) OS << "(newline)";
            OS << "\n";
            ++Indent;
            for (const auto &a : v.args) {
              indent(); dumpExpr(*a);
            }
            --Indent;
          } else if constexpr (std::is_same_v<T, SUnreachable>) {
            OS << "SUnreachable\n";
          } else if constexpr (std::is_same_v<T, SPragma>) {
            OS << "SPragma(" << v.name << ")\n";
            ++Indent;
            for (const auto &a : v.args) {
              indent(); dumpExpr(*a);
            }
            --Indent;
          }
        },
        stmt.desc);
  }

  // Declarations

  llvm::StringRef subprogramTypeName(SubprogramType st) {
    switch (st) {
    case SubprogramType::Procedure: return "Procedure";
    case SubprogramType::Function: return "Function";
    case SubprogramType::Getter: return "Getter";
    case SubprogramType::Setter: return "Setter";
    }
    return "?";
  }

  llvm::StringRef globalDeclKeywordName(GlobalDeclKeyword kw) {
    switch (kw) {
    case GlobalDeclKeyword::Constant: return "constant";
    case GlobalDeclKeyword::Config: return "config";
    case GlobalDeclKeyword::Let: return "let";
    case GlobalDeclKeyword::Var: return "var";
    }
    return "?";
  }

  void dumpDecl(const Decl &decl) {
    std::visit(
        [&](auto &&v) {
          using T = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<T, Func>) {
            OS << subprogramTypeName(v.subprogramType) << " " << v.name << "\n";
            ++Indent;
            if (!v.parameters.empty()) {
              indent(); OS << "parameters:\n";
              ++Indent;
              for (const auto &[name, ty] : v.parameters) {
                indent(); OS << name;
                if (ty) { OS << ": "; dumpTy(**ty); }
                else OS << "\n";
              }
              --Indent;
            }
            if (!v.args.empty()) {
              indent(); OS << "args:\n";
              ++Indent;
              for (const auto &[name, ty] : v.args) {
                indent(); OS << name << ": "; dumpTy(*ty);
              }
              --Indent;
            }
            if (v.returnType) {
              indent(); OS << "return: "; dumpTy(**v.returnType);
            }
            std::visit(
                [&](auto &&body) {
                  using B = std::decay_t<decltype(body)>;
                  if constexpr (std::is_same_v<B, SubprogramBodyASL>) {
                    indent(); OS << "body: "; dumpStmt(*body.body);
                  } else if constexpr (std::is_same_v<B, SubprogramBodyPrimitive>) {
                    indent(); OS << "body: <primitive>\n";
                  }
                },
                v.body);
            --Indent;
          } else if constexpr (std::is_same_v<T, GlobalStorage>) {
            OS << "GlobalStorage(" << globalDeclKeywordName(v.keyword) << " "
               << v.name << ")\n";
            ++Indent;
            if (v.ty) {
              indent(); OS << "ty: "; dumpTy(**v.ty);
            }
            if (v.initialValue) {
              indent(); OS << "init: "; dumpExpr(**v.initialValue);
            }
            --Indent;
          } else if constexpr (std::is_same_v<T, TypeDecl>) {
            OS << "TypeDecl(" << v.name << ")\n";
            ++Indent;
            indent(); OS << "ty: "; dumpTy(*v.ty);
            --Indent;
          } else if constexpr (std::is_same_v<T, Pragma>) {
            OS << "Pragma(" << v.name << ")\n";
            ++Indent;
            for (const auto &a : v.args) {
              indent(); dumpExpr(*a);
            }
            --Indent;
          }
        },
        decl.desc);
  }

public:
  ASTDumper(llvm::raw_ostream &os) : OS(os) {}

  void dumpAST(const AST &ast) {
    for (const auto &decl : ast)
      dumpDecl(decl);
  }

  void dumpDeclPublic(const Decl &decl) { dumpDecl(decl); }
  void dumpExprPublic(const Expr &expr) { dumpExpr(expr); }
  void dumpStmtPublic(const Stmt &stmt) { dumpStmt(stmt); }
  void dumpTyPublic(const Ty &ty) { dumpTy(ty); }
};

} // namespace

namespace slkit {
namespace ast {

void dump(const AST &ast, llvm::raw_ostream &os) {
  ASTDumper(os).dumpAST(ast);
}

void dump(const Decl &decl, llvm::raw_ostream &os) {
  ASTDumper(os).dumpDeclPublic(decl);
}

void dump(const Expr &expr, llvm::raw_ostream &os) {
  ASTDumper(os).dumpExprPublic(expr);
}

void dump(const Stmt &stmt, llvm::raw_ostream &os) {
  ASTDumper(os).dumpStmtPublic(stmt);
}

void dump(const Ty &ty, llvm::raw_ostream &os) {
  ASTDumper(os).dumpTyPublic(ty);
}

} // namespace ast
} // namespace slkit
