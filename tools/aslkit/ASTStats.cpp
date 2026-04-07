#include "ASTStats.h"

using namespace aslkit;
using namespace aslkit::ast;

void ASTStats::walkExpr(const Expr &e) {
  std::visit(
      [&](const auto &v) {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, ELiteral>)
          eLiteral++;
        else if constexpr (std::is_same_v<T, EVar>)
          eVar++;
        else if constexpr (std::is_same_v<T, EATC>) {
          eATC++;
          walkExpr(*v.expr);
        } else if constexpr (std::is_same_v<T, EBinop>) {
          eBinop++;
          walkExpr(*v.lhs);
          walkExpr(*v.rhs);
        } else if constexpr (std::is_same_v<T, EUnop>) {
          eUnop++;
          walkExpr(*v.expr);
        } else if constexpr (std::is_same_v<T, ECall>) {
          eCall++;
          for (auto &a : v.call.args)
            walkExpr(*a);
        } else if constexpr (std::is_same_v<T, ESlice>) {
          eSlice++;
          walkExpr(*v.expr);
        } else if constexpr (std::is_same_v<T, ECond>) {
          eCond++;
          walkExpr(*v.cond);
          walkExpr(*v.thenE);
          walkExpr(*v.elseE);
        } else if constexpr (std::is_same_v<T, EGetArray>) {
          eGetArray++;
          walkExpr(*v.base);
          walkExpr(*v.index);
        } else if constexpr (std::is_same_v<T, EGetEnumArray>) {
          eGetEnumArray++;
          walkExpr(*v.base);
          walkExpr(*v.index);
        } else if constexpr (std::is_same_v<T, EGetField>) {
          eGetField++;
          walkExpr(*v.expr);
        } else if constexpr (std::is_same_v<T, EGetFields>) {
          eGetFields++;
          walkExpr(*v.expr);
        } else if constexpr (std::is_same_v<T, EGetCollectionFields>)
          eGetCollectionFields++;
        else if constexpr (std::is_same_v<T, EGetItem>) {
          eGetItem++;
          walkExpr(*v.expr);
        } else if constexpr (std::is_same_v<T, ERecord>) {
          eRecord++;
          for (auto &[n, e2] : v.fields)
            walkExpr(*e2);
        } else if constexpr (std::is_same_v<T, ETuple>) {
          eTuple++;
          for (auto &e2 : v.exprs)
            walkExpr(*e2);
        } else if constexpr (std::is_same_v<T, EArray>)
          eArray++;
        else if constexpr (std::is_same_v<T, EEnumArray>)
          eEnumArray++;
        else if constexpr (std::is_same_v<T, EArbitrary>)
          eArbitrary++;
        else if constexpr (std::is_same_v<T, EPattern>) {
          ePattern++;
          walkExpr(*v.expr);
        }
      },
      e.desc);
}

void ASTStats::walkLExpr(const LExpr &le) {
  std::visit(
      [&](const auto &v) {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, LEDiscard>)
          leDiscard++;
        else if constexpr (std::is_same_v<T, LEVar>)
          leVar++;
        else if constexpr (std::is_same_v<T, LESlice>) {
          leSlice++;
          walkLExpr(*v.lexpr);
        } else if constexpr (std::is_same_v<T, LESetArray>) {
          leSetArray++;
          walkLExpr(*v.lexpr);
        } else if constexpr (std::is_same_v<T, LESetEnumArray>) {
          leSetEnumArray++;
          walkLExpr(*v.lexpr);
        } else if constexpr (std::is_same_v<T, LESetField>) {
          leSetField++;
          walkLExpr(*v.lexpr);
        } else if constexpr (std::is_same_v<T, LESetFields>) {
          leSetFields++;
          walkLExpr(*v.lexpr);
        } else if constexpr (std::is_same_v<T, LESetCollectionFields>)
          leSetCollectionFields++;
        else if constexpr (std::is_same_v<T, LEDestructuring>) {
          leDestructuring++;
          for (auto &l : v.lexprs)
            walkLExpr(*l);
        }
      },
      le.desc);
}

void ASTStats::walkStmt(const Stmt &s) {
  std::visit(
      [&](const auto &v) {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, SPass>)
          sPass++;
        else if constexpr (std::is_same_v<T, SSeq>) {
          sSeq++;
          walkStmt(*v.s1);
          walkStmt(*v.s2);
        } else if constexpr (std::is_same_v<T, SDecl>) {
          sDecl++;
          if (std::holds_alternative<LDIVar>(v.item))
            ldiVar++;
          else
            ldiTuple++;
          if (v.init)
            walkExpr(**v.init);
        } else if constexpr (std::is_same_v<T, SAssign>) {
          sAssign++;
          walkLExpr(*v.lexpr);
          walkExpr(*v.expr);
        } else if constexpr (std::is_same_v<T, SCall>) {
          sCall++;
          for (auto &a : v.call.args)
            walkExpr(*a);
        } else if constexpr (std::is_same_v<T, SReturn>) {
          sReturn++;
          if (v.expr)
            walkExpr(**v.expr);
        } else if constexpr (std::is_same_v<T, SCond>) {
          sCond++;
          walkExpr(*v.cond);
          walkStmt(*v.thenS);
          walkStmt(*v.elseS);
        } else if constexpr (std::is_same_v<T, SAssert>) {
          sAssert++;
          walkExpr(*v.expr);
        } else if constexpr (std::is_same_v<T, SFor>) {
          sFor++;
          walkExpr(*v.startE);
          walkExpr(*v.endE);
          walkStmt(*v.body);
        } else if constexpr (std::is_same_v<T, SWhile>) {
          sWhile++;
          walkExpr(*v.cond);
          walkStmt(*v.body);
        } else if constexpr (std::is_same_v<T, SRepeat>) {
          sRepeat++;
          walkStmt(*v.body);
          walkExpr(*v.cond);
        } else if constexpr (std::is_same_v<T, SThrow>) {
          sThrow++;
          walkExpr(*v.expr);
        } else if constexpr (std::is_same_v<T, STry>) {
          sTry++;
          walkStmt(*v.body);
          for (auto &c : v.catchers)
            walkStmt(*c.stmt);
          if (v.otherwise)
            walkStmt(**v.otherwise);
        } else if constexpr (std::is_same_v<T, SPrint>) {
          sPrint++;
          for (auto &a : v.args)
            walkExpr(*a);
        } else if constexpr (std::is_same_v<T, SUnreachable>)
          sUnreachable++;
        else if constexpr (std::is_same_v<T, SPragma>)
          sPragma++;
      },
      s.desc);
}

void ASTStats::walk(const std::vector<Decl> &decls) {
  for (auto &d : decls) {
    if (auto *f = std::get_if<Func>(&d.desc)) {
      if (auto *asl = std::get_if<SubprogramBodyASL>(&f->body))
        walkStmt(*asl->body);
    }
  }
}

void ASTStats::print(llvm::raw_ostream &os) {
  auto p = [&](const char *name, size_t n) {
    if (n > 0)
      os << "  " << name << ": " << n << "\n";
  };
  os << "=== Expressions ===\n";
  p("ELiteral", eLiteral);
  p("EVar", eVar);
  p("EATC", eATC);
  p("EBinop", eBinop);
  p("EUnop", eUnop);
  p("ECall", eCall);
  p("ESlice", eSlice);
  p("ECond", eCond);
  p("EGetArray", eGetArray);
  p("EGetEnumArray", eGetEnumArray);
  p("EGetField", eGetField);
  p("EGetFields", eGetFields);
  p("EGetCollectionFields", eGetCollectionFields);
  p("EGetItem", eGetItem);
  p("ERecord", eRecord);
  p("ETuple", eTuple);
  p("EArray", eArray);
  p("EEnumArray", eEnumArray);
  p("EArbitrary", eArbitrary);
  p("EPattern", ePattern);
  os << "\n=== Statements ===\n";
  p("SPass", sPass);
  p("SSeq", sSeq);
  p("SDecl", sDecl);
  p("SAssign", sAssign);
  p("SCall", sCall);
  p("SReturn", sReturn);
  p("SCond", sCond);
  p("SAssert", sAssert);
  p("SFor", sFor);
  p("SWhile", sWhile);
  p("SRepeat", sRepeat);
  p("SThrow", sThrow);
  p("STry", sTry);
  p("SPrint", sPrint);
  p("SUnreachable", sUnreachable);
  p("SPragma", sPragma);
  os << "\n=== L-Expressions ===\n";
  p("LEDiscard", leDiscard);
  p("LEVar", leVar);
  p("LESlice", leSlice);
  p("LESetArray", leSetArray);
  p("LESetEnumArray", leSetEnumArray);
  p("LESetField", leSetField);
  p("LESetFields", leSetFields);
  p("LESetCollectionFields", leSetCollectionFields);
  p("LEDestructuring", leDestructuring);
  os << "\n=== Declarations ===\n";
  p("LDIVar", ldiVar);
  p("LDITuple", ldiTuple);
}
