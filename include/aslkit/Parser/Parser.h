//===- Parser.h - ASL parser --------------------------------------*- C++ -*-===//

#ifndef ASLKIT_PARSER_PARSER_H
#define ASLKIT_PARSER_PARSER_H

#include "aslkit/AST/AST.h"
#include "aslkit/Lexer/Lexer.h"
#include <string_view>

namespace aslkit {

// ParseResult: false = success, true = error (matches LLVM convention)
using ParseResult = bool;

class Parser {
public:
  Parser(Lexer &lexer);

  ParseResult parseSpecification(Specification &spec);

private:
  // Token management
  const Token &getToken() const { return tok; }
  Token consumeToken();
  bool consumeIf(TokenKind kind);
  bool consumeIfKeyword(std::string_view kw);
  ParseResult parseToken(TokenKind kind, const char *msg);
  ParseResult parseKeyword(std::string_view kw, const char *msg);
  ParseResult parseIdentifier(std::string &result);
  ParseResult parseSemicolon();

  // Error reporting
  ParseResult emitError(const char *msg);
  ParseResult emitError(SourceLocation loc, const char *msg);

  // Declarations
  ParseResult parseDecl(DeclPtr &result);
  ParseResult parseFuncDecl(DeclPtr &result, Qualifier qual, bool isImpdef);
  ParseResult parseAccessorDecl(DeclPtr &result, bool isImpdef);
  ParseResult parseTypeDecl(DeclPtr &result);
  ParseResult parseGlobalDecl(DeclPtr &result);

  // Function components
  ParseResult parseParamsOpt(std::vector<Param> &result);
  ParseResult parseFuncArgs(std::vector<Param> &result);
  ParseResult parseReturnType(TypePtr &result);
  ParseResult parseFuncBody(std::vector<StmtPtr> &result);

  // Types
  ParseResult parseType(TypePtr &result);
  ParseResult parseConstraintKind(std::vector<Type::Constraint> &result,
                                  bool &pending);

  // Statements
  ParseResult parseStmt(StmtPtr &result);
  ParseResult parseStmtList(std::vector<StmtPtr> &result);
  ParseResult parseSElse(std::vector<StmtPtr> &result);

  // Left-hand side expressions
  ParseResult parseLExpr(ExprPtr &result);
  ParseResult parseBasicLExpr(ExprPtr &result);
  ParseResult parseAccess(ExprPtr &base, ExprPtr &result);

  // Expressions (Pratt parser)
  ParseResult parseExpr(ExprPtr &result);
  ParseResult parsePrimaryExpr(ExprPtr &result);
  ParseResult parseExprPrec(ExprPtr &result, int minPrec);
  ParseResult parseCallOrIdent(ExprPtr &result);
  ParseResult parseSlices(std::vector<Slice> &result);
  ParseResult parseSlice(Slice &result);

  int getBinopPrec() const;
  BinaryOp getBinop() const;
  bool isBinop() const;
  bool isUnop() const;

  Lexer &lexer;
  Token tok;
};

} // namespace aslkit

#endif // ASLKIT_PARSER_PARSER_H
